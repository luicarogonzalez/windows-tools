using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using System.Text;

namespace QuickSearch;

/// <summary>A result with its full path.</summary>
internal readonly record struct RankedPath(int Score, string Path, ResultKind Kind);

/// <summary>Total number of results of each kind and the best of each one, sorted by score.</summary>
internal readonly record struct SearchResult(int[] Counts, List<RankedPath> Best);

/// <summary>
/// Compressed in-memory index of every name on a volume, read directly from the MFT. A file with
/// several names (hard links) has one entry for each. Size and date are not stored: Windows is asked
/// for them only for the results that are shown.
/// </summary>
internal sealed unsafe class VolumeIndex
{
    private const uint RootRecord = 5;
    private const int RecordsPerRead = 1024; // 1 MB per read with normal 1 KB records
    private const int MaxDepth = 1024;

    // Folders that are almost never what is being looked for. Their files still show up, but further down.
    private static readonly HashSet<string> NoisyFolders = new(StringComparer.OrdinalIgnoreCase)
    {
        "node_modules", ".git", "__pycache__", ".cache", "AppData", "WinSxS", "Package Cache", "$Recycle.Bin",
    };
    private static readonly HashSet<string> NoisyRootFolders = new(StringComparer.OrdinalIgnoreCase)
    {
        "Windows", "ProgramData", "$Extend", "System Volume Information",
    };

    private sealed record FolderScope(uint Folder, Segment[] Segments, bool[] Inside);

    private readonly NtfsVolume _volume;
    private readonly WeakReference<FolderScope> _lastScope = new(null!);
    private readonly Segment.Builder _updateBuilder = new(); // only for Update, always on the same thread
    private int _unreadable;

    // Updating replaces the whole array, so a search in progress keeps seeing its own intact.
    private volatile Segment[] _segments;

    public char Drive => _volume.Drive;
    public int Count => _segments.Sum(s => s.Count);
    public int Unreadable => _unreadable;
    public long MftBytes => _volume.MftLength;
    public int MftRuns => _volume.RunCount;
    public TimeSpan BuildTime { get; }
    public long MemoryBytes => _segments.Sum(s => s.MemoryBytes);

    public static IEnumerable<char> FixedNtfsDrives() =>
        DriveInfo.GetDrives()
            .Where(d => d is { DriveType: DriveType.Fixed, IsReady: true, DriveFormat: "NTFS" })
            .Select(d => d.Name[0]);

    public VolumeIndex(char drive)
    {
        long start = Stopwatch.GetTimestamp();

        _volume = new NtfsVolume(drive);
        int recordCount = checked((int)(_volume.MftLength / _volume.RecordSize));
        Segment[] segments = new Segment[(recordCount + Segment.RecordCount - 1) / Segment.RecordCount];

        List<uint> noisy = [];
        List<StrayName> strays = Scan(segments, recordCount, noisy);
        Parallel.ForEach(
            strays.GroupBy(s => (int)(s.Record / Segment.RecordCount)),
            () => new Segment.Builder(),
            (group, _, builder) =>
            {
                segments[group.Key] = segments[group.Key].With(group, builder);
                return builder;
            },
            _ => { });

        bool[] noisyFolders = MarkInside(segments, noisy);
        Parallel.ForEach(segments, segment => segment.MarkNoise(noisyFolders));

        _segments = segments;
        BuildTime = Stopwatch.GetElapsedTime(start);
    }

    /// <summary>Searches the volume's names.</summary>
    /// <param name="folder">Record of the folder to search in, with its subfolders; null for the whole drive.</param>
    /// <param name="kind">Return only results of this kind.</param>
    public SearchResult Search(NameQuery query, uint? folder = null, ResultKind? kind = null)
    {
        Segment[] segments = _segments;
        bool[]? scope = folder is null ? null : GetFolderScope(segments, folder.Value);

        HitCollector[] collectors = new HitCollector[Environment.ProcessorCount];
        int next = -1;
        Parallel.For(0, collectors.Length, worker =>
        {
            // One buffer per thread and not ArrayPool, which holds on to tens of MB after searching.
            Segment.SearchBuffer buffer = new();
            HitCollector hits = collectors[worker] = new HitCollector(kind);
            int i;
            while ((i = Interlocked.Increment(ref next)) < segments.Length)
                segments[i].Search(query, i, scope, hits, buffer);
        });

        List<Hit> best = collectors.SelectMany(c => c.Best)
            .GroupBy(h => h.Kind)
            .SelectMany(g => g.Order().Take(HitCollector.Capacity(g.Key, kind)))
            .Order().ToList();
        int[] counts = new int[ResultKinds.Count];
        foreach (HitCollector collector in collectors)
        {
            for (int i = 0; i < counts.Length; i++)
                counts[i] += collector.Counts[i];
        }
        PathReader reader = new(Drive, segments);
        return new SearchResult(counts, best.AsParallel().AsOrdered().Select(reader.Read).ToList());
    }

    /// <summary>
    /// Reads the given records again and rebuilds only the segments they are in. It must be called from a single
    /// thread; searches can go on in the meantime.
    /// </summary>
    public void Update(IReadOnlyCollection<uint> records)
    {
        List<StrayName> names = [];
        using (var handle = _volume.OpenHandle())
        {
            foreach (uint record in records.Where(r => r != RootRecord))
                _volume.ReadCurrentNames(handle, record, names);
        }

        Segment.Builder builder = _updateBuilder;
        Segment[] current = _segments;
        int needed = (int)(records.Max() / Segment.RecordCount) + 1;
        Segment[] updated = new Segment[Math.Max(current.Length, needed)];
        current.CopyTo(updated, 0);
        for (int i = current.Length; i < updated.Length; i++)
            updated[i] = builder.Build(); // the MFT grew

        ILookup<int, StrayName> namesBySegment = names.ToLookup(n => (int)(n.Record / Segment.RecordCount));
        var changes = records
            .GroupBy(r => (int)(r / Segment.RecordCount), r => (int)(r % Segment.RecordCount))
            .Select(g => (Segment: g.Key, Records: g.ToHashSet()))
            .ToList();
        foreach (var (segment, changed) in changes)
            updated[segment] = updated[segment].With(namesBySegment[segment], builder, changed);

        // Only once every segment is ready can the new folders be climbed.
        PathReader reader = new(Drive, updated, records);
        foreach (var (segment, changed) in changes)
            reader.MarkNoise(segment, changed);

        _segments = updated;
    }

    public IEnumerable<string> AllPaths()
    {
        Segment[] segments = _segments;
        PathReader reader = new(Drive, segments);
        return Enumerable.Range(0, segments.Length).AsParallel().SelectMany(segment =>
            Enumerable.Range(0, segments[segment].Count).Select(index => reader.Read(new Hit(0, new Entry(segment, index), ResultKind.Other)).Path));
    }

    private static bool IsNoisyFolder(uint parent, ReadOnlySpan<char> name) =>
        NoisyFolders.GetAlternateLookup<ReadOnlySpan<char>>().Contains(name)
        || (parent == RootRecord && NoisyRootFolders.GetAlternateLookup<ReadOnlySpan<char>>().Contains(name));

    /// <summary>Climbs an index folder by folder. Remembers the segments it has already decompressed.</summary>
    /// <param name="changed">Records whose folders may not be marked as internal yet.</param>
    private sealed class PathReader(char drive, Segment[] segments, IReadOnlyCollection<uint>? changed = null)
    {
        // If two threads decompress the same segment at once, only a little work is wasted.
        private readonly SegmentNames?[] _names = new SegmentNames?[segments.Length];
        private readonly SegmentLinks?[] _links = new SegmentLinks?[segments.Length];

        public RankedPath Read(Hit hit)
        {
            List<string> names = [];
            Entry entry = hit.Entry;
            while (true)
            {
                names.Add(Names(entry.Segment).Get(entry.Index));

                uint parent = Links(entry.Segment).GetParent(entry.Index);
                if (parent == RootRecord)
                    break;

                if (FindFolder(parent) is not { } folder || names.Count == MaxDepth)
                {
                    // The folder changed while the disk was being read. '<' cannot appear in a real name.
                    names.Add("<unknown folder>");
                    break;
                }
                entry = folder;
            }

            StringBuilder path = new($"{drive}:");
            for (int i = names.Count - 1; i >= 0; i--)
                path.Append('\\').Append(names[i]);
            return new RankedPath(hit.Score, path.ToString(), hit.Kind);
        }

        /// <summary>Notes which of the names in those records are in internal folders.</summary>
        public void MarkNoise(int segment, HashSet<int> records)
        {
            SegmentLinks links = Links(segment);
            for (int i = 0; i < segments[segment].Count; i++)
            {
                if (records.Contains(links.GetRecord(i)) && IsInsideNoisyFolder(links.GetParent(i)))
                    segments[segment].MarkNoise(i);
            }
        }

        /// <summary>A folder is already marked if it is inside an internal one. Only the ones that just changed have to be climbed.</summary>
        private bool IsInsideNoisyFolder(uint folder)
        {
            for (int depth = 0; depth < MaxDepth && folder != RootRecord && FindFolder(folder) is { } entry; depth++)
            {
                uint parent = Links(entry.Segment).GetParent(entry.Index);
                if (segments[entry.Segment].IsNoise(entry.Index) || IsNoisyFolder(parent, Names(entry.Segment).Get(entry.Index)))
                    return true;
                if (changed?.Contains(folder) != true)
                    return false;
                folder = parent;
            }
            return false;
        }

        private Entry? FindFolder(uint record)
        {
            int segment = (int)(record / Segment.RecordCount);
            int index = segment < segments.Length ? Links(segment).FindDirectory(record) : -1;
            return index < 0 ? null : new Entry(segment, index);
        }

        private SegmentNames Names(int segment) => _names[segment] ??= segments[segment].ExpandNames();

        private SegmentLinks Links(int segment) => _links[segment] ??= segments[segment].ExpandLinks();
    }

    /// <summary>
    /// Marks a folder and all the ones it contains. The last one is remembered as long as the memory is not needed,
    /// because while typing, the search in the same folder is repeated with every letter.
    /// </summary>
    private bool[] GetFolderScope(Segment[] segments, uint folder)
    {
        if (_lastScope.TryGetTarget(out FolderScope? last) && last.Folder == folder && last.Segments == segments)
            return last.Inside;

        FolderScope scope = new(folder, segments, MarkInside(segments, [folder]));
        _lastScope.SetTarget(scope);
        return scope.Inside;
    }

    private static bool[] MarkInside(Segment[] segments, IEnumerable<uint> roots)
    {
        int recordCount = segments.Length * Segment.RecordCount;
        uint[] parents = new uint[recordCount]; // 0 if the record is not a folder
        Parallel.For(0, segments.Length, i =>
        {
            SegmentLinks links = segments[i].ExpandLinks();
            for (int j = 0; j < segments[i].Count; j++)
            {
                if (links.IsDirectory(j))
                    parents[i * Segment.RecordCount + links.GetRecord(j)] = links.GetParent(j);
            }
        });

        bool[] inside = new bool[recordCount];
        bool[] known = new bool[recordCount];
        foreach (uint root in roots)
        {
            if (root < recordCount)
                inside[root] = known[root] = true;
        }

        List<uint> chain = [];
        for (uint folder = 0; folder < recordCount; folder++)
        {
            if (parents[folder] == 0)
                continue;

            // Climbs to a folder that is already resolved. Marking on the way avoids going in circles if there were a cycle.
            chain.Clear();
            uint current = folder;
            while (current < recordCount && !known[current])
            {
                known[current] = true;
                chain.Add(current);
                current = parents[current];
            }
            if (current < recordCount && inside[current])
            {
                foreach (uint item in chain)
                    inside[item] = true;
            }
        }
        return inside;
    }

    /// <summary>
    /// Reads the MFT with several threads, one segment at a time. Returns the names that were in extension
    /// records, which have to be moved to their owner's segment, and notes the internal folders.
    /// </summary>
    private List<StrayName> Scan(Segment[] segments, int recordCount, List<uint> noisy)
    {
        List<StrayName> strays = [];
        int next = -1;
        Exception? failure = null;

        Thread[] workers = new Thread[Math.Clamp(Environment.ProcessorCount, 1, 8)];
        for (int i = 0; i < workers.Length; i++)
        {
            workers[i] = new Thread(Work) { Priority = ThreadPriority.BelowNormal };
            workers[i].Start();
        }
        foreach (Thread worker in workers)
            worker.Join();

        if (failure is not null)
            ExceptionDispatchInfo.Throw(failure);
        return strays;

        void Work()
        {
            int recordSize = _volume.RecordSize;
            byte* buffer = (byte*)NativeMemory.AlignedAlloc((nuint)(RecordsPerRead * recordSize), 4096);
            try
            {
                using var handle = _volume.OpenHandle();
                Segment.Builder builder = new();
                List<StrayName> foundStrays = [];
                List<uint> foundNoisy = [];
                int segment;
                while (Volatile.Read(ref failure) is null && (segment = Interlocked.Increment(ref next)) < segments.Length)
                {
                    int end = Math.Min((segment + 1) * Segment.RecordCount, recordCount);
                    for (int first = segment * Segment.RecordCount; first < end; first += RecordsPerRead)
                    {
                        int count = Math.Min(RecordsPerRead, end - first);
                        _volume.ReadMft(handle, (long)first * recordSize, buffer, count * recordSize);
                        Parse(buffer, first, count, recordCount, builder, foundStrays, foundNoisy);
                    }
                    segments[segment] = builder.Build();
                }
                lock (strays)
                {
                    strays.AddRange(foundStrays);
                    noisy.AddRange(foundNoisy);
                }
            }
            catch (Exception e)
            {
                Interlocked.CompareExchange(ref failure, e, null);
            }
            finally
            {
                NativeMemory.AlignedFree(buffer);
            }
        }
    }

    [MethodImpl(MethodImplOptions.AggressiveOptimization)]
    private void Parse(byte* buffer, int first, int count, int recordCount, Segment.Builder builder, List<StrayName> strays, List<uint> noisy)
    {
        const uint fileSignature = 0x454C4946; // "FILE"
        const uint badSignature = 0x44414142;  // "BAAD"
        int recordSize = _volume.RecordSize;
        int unreadable = 0;

        for (int i = 0; i < count; i++)
        {
            byte* record = buffer + (long)i * recordSize;
            uint signature = *(uint*)record;
            if (signature != fileSignature)
            {
                if (signature == badSignature)
                    unreadable++;
                continue;
            }

            ushort flags = *(ushort*)(record + 22);
            if ((flags & 1) == 0)
                continue; // deleted file

            // A file that does not fit in one record uses extension records, which point to the base record.
            ulong baseReference = *(ulong*)(record + 32);
            uint owner = baseReference == 0 ? (uint)(first + i) : (uint)baseReference;

            if (owner >= recordCount || !NtfsVolume.ApplyFixup(record, recordSize))
            {
                unreadable++;
                continue;
            }
            if (owner == RootRecord)
                continue;

            FileNames names = new(record, recordSize);
            while (names.Next())
            {
                if (baseReference == 0)
                    builder.Add(owner, names.IsDirectory, names.Parent, names.Name);
                else
                    strays.Add(new StrayName(owner, names.IsDirectory, names.Parent, names.Name.ToString()));

                if (names.IsDirectory && IsNoisyFolder(names.Parent, names.Name))
                    noisy.Add(owner);
            }
        }

        if (unreadable > 0)
            Interlocked.Add(ref _unreadable, unreadable);
    }
}
