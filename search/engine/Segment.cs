using System.IO.Compression;
using System.Runtime.InteropServices;

namespace QuickSearch;

/// <summary>A name that appeared in an extension record and belongs to another record.</summary>
internal readonly record struct StrayName(uint Record, bool IsDirectory, uint Parent, string Name);

/// <summary>
/// The names of 4096 consecutive MFT records, sorted by record and compressed. Searching only
/// decompresses the names; the location of each one is decompressed separately, to build paths.
/// Everything is in one block outside .NET's memory. If it were inside, every cleanup of that memory would go
/// through the whole index and bring it back into RAM.
/// </summary>
internal sealed unsafe class Segment
{
    public const int RecordCount = 4096;

    /// <summary>How much a result drops for being in an internal folder, such as node_modules or Windows.</summary>
    private const int NoisePenalty = 2 * NameQuery.RankStep;

    // Quality 3 compresses almost as well as the slower ones; the 2^18 window covers a normal segment.
    private const int CompressionQuality = 3;
    private const int CompressionWindow = 18;

    // The four parts of the block, in this order. Whoever uses them has to keep the segment alive until the end:
    // the block is freed when .NET sees that nobody needs the segment any more.
    private readonly byte* _data;
    private readonly int _namesSize; // compressed
    private readonly int _linksSize;
    private readonly int _namesLength; // decompressed
    private readonly int _linksLength;

    private int BitWords => (Count + 63) / 64;
    private Span<ulong> Noise => new(_data, BitWords); // one bit per name: it is in an internal folder
    private Span<ulong> Folders => new(_data + 8 * BitWords, BitWords); // one bit per name: it is a folder
    private Span<byte> Names => new(_data + 16 * BitWords, _namesSize); // names one after another, each ending in 0
    private Span<byte> Links => new(_data + 16 * BitWords + _namesSize, _linksSize); // record and folder of each name

    public int Count { get; }
    public long MemoryBytes => 16L * BitWords + _namesSize + _linksSize;

    private Segment(int count, ReadOnlySpan<byte> names, int namesLength, ReadOnlySpan<byte> links, int linksLength, List<int> noise, List<int> folders)
    {
        Count = count;
        _namesSize = names.Length;
        _linksSize = links.Length;
        _namesLength = namesLength;
        _linksLength = linksLength;
        _data = (byte*)NativeMemory.AllocZeroed((nuint)MemoryBytes);

        names.CopyTo(Names);
        links.CopyTo(Links);
        foreach (int index in noise)
            Set(Noise, index);
        foreach (int index in folders)
            Set(Folders, index);
    }

    ~Segment() => NativeMemory.Free(_data);

    /// <summary>A search thread's workspace. It grows up to the largest segment it comes across.</summary>
    public sealed class SearchBuffer
    {
        public byte[] Bytes = [];
        public char[] Chars = [];
    }

    /// <summary>Adds the names that match to <paramref name="hits"/>.</summary>
    /// <param name="number">This segment's number within the volume.</param>
    /// <param name="scope">If not null, only names whose folder is marked count.</param>
    public void Search(NameQuery query, int number, bool[]? scope, HitCollector hits, SearchBuffer buffer)
    {
        if (buffer.Bytes.Length < _namesLength)
        {
            buffer.Bytes = new byte[_namesLength];
            buffer.Chars = new char[_namesLength];
        }

        Span<byte> bytes = buffer.Bytes.AsSpan(0, _namesLength);
        Decompress(Names, bytes);
        ReadOnlySpan<char> names = buffer.Chars.AsSpan(0, NameCodec.Decode(bytes, buffer.Chars, query.IgnoreAccents));

        SegmentLinks? links = null;
        for (int index = 0; names.Length > 0; index++)
        {
            int score;
            int length;
            ReadOnlySpan<char> name;
            if (query.MainTerm is not null)
            {
                // Jumps straight to the next name that contains the main word.
                int offset = names.IndexOfAny(query.MainTerm);
                if (offset < 0)
                    break;
                index += names[..offset].Count('\0');
                names = names[(names[..offset].LastIndexOf('\0') + 1)..];
                length = names.IndexOf('\0');
                name = names[..length];
                score = query.ScoreCandidate(name);
            }
            else
            {
                length = names.IndexOf('\0');
                name = names[..length];
                score = query.Score(name);
            }
            names = names[(length + 1)..];

            if (score < 0)
                continue;
            if (scope is not null)
            {
                links ??= ExpandLinks();
                uint parent = links.GetParent(index);
                if (parent >= scope.Length || !scope[parent])
                    continue;
            }
            else if (IsSet(Noise, index))
            {
                score += NoisePenalty;
            }
            hits.Add(score, new Entry(number, index), ResultKinds.Of(name, IsSet(Folders, index)));
        }
        GC.KeepAlive(this);
    }

    /// <summary>Notes which names are in internal folders. Called once, before using the index.</summary>
    public void MarkNoise(bool[] noisyFolders)
    {
        SegmentLinks links = ExpandLinks();
        for (int i = 0; i < Count; i++)
        {
            uint parent = links.GetParent(i);
            if (parent < noisyFolders.Length && noisyFolders[parent])
                MarkNoise(i);
        }
    }

    public void MarkNoise(int index)
    {
        Set(Noise, index);
        GC.KeepAlive(this);
    }

    /// <summary>Whether a name is in an internal folder.</summary>
    public bool IsNoise(int index)
    {
        bool noise = IsSet(Noise, index);
        GC.KeepAlive(this);
        return noise;
    }

    private static void Set(Span<ulong> bits, int index) => bits[index / 64] |= 1UL << (index % 64);

    private static bool IsSet(ReadOnlySpan<ulong> bits, int index) => (bits[index / 64] >> (index % 64) & 1) != 0;

    public SegmentLinks ExpandLinks()
    {
        byte[] links = new byte[_linksLength];
        Decompress(Links, links);
        GC.KeepAlive(this);
        return new SegmentLinks(Count, links);
    }

    public SegmentNames ExpandNames()
    {
        byte[] names = new byte[_namesLength];
        Decompress(Names, names);
        GC.KeepAlive(this);
        return new SegmentNames(Count, names);
    }

    /// <summary>Returns a new segment with the added names in their place.</summary>
    /// <param name="replaced">Records (within the segment) whose previous names are discarded.</param>
    public Segment With(IEnumerable<StrayName> added, Builder builder, HashSet<int>? replaced = null)
    {
        // The names that stay are copied as they are, without creating a string for each one.
        byte[] names = builder.OldNames(_namesLength);
        Decompress(Names, names.AsSpan(0, _namesLength));
        SegmentLinks links = builder.OldLinks(Count, Links, _linksLength);
        int index = 0;
        int position = 0;
        foreach (StrayName name in added.OrderBy(s => s.Record))
        {
            CopyUntil((int)(name.Record % RecordCount));
            builder.Add(name.Record, name.IsDirectory, name.Parent, name.Name);
        }
        CopyUntil(RecordCount);
        GC.KeepAlive(this);
        return builder.Build();

        void CopyUntil(int record)
        {
            for (; index < Count && links.GetRecord(index) <= record; index++)
            {
                int length = names.AsSpan(position).IndexOf((byte)0) + 1;
                if (replaced?.Contains(links.GetRecord(index)) != true)
                    builder.AddEncoded((uint)links.GetRecord(index), links.IsDirectory(index), links.GetParent(index), names.AsSpan(position, length), IsSet(Noise, index));
                position += length;
            }
        }
    }

    private static void Decompress(ReadOnlySpan<byte> source, Span<byte> destination)
    {
        if (!BrotliDecoder.TryDecompress(source, destination, out int written) || written != destination.Length)
            throw new InvalidDataException("Damaged index segment");
    }

    /// <summary>Builds and compresses segments with reusable buffers. It cannot be shared between threads.</summary>
    public sealed class Builder
    {
        private readonly List<ushort> _records = new(RecordCount);
        private readonly List<uint> _parents = new(RecordCount);
        private readonly List<int> _noise = [];
        private readonly List<int> _folders = [];
        private byte[] _names = new byte[RecordCount * 32];
        private byte[] _links = [];
        private byte[] _packedNames = [];
        private byte[] _packedLinks = [];
        private int _length;

        // For the segment being replaced.
        private readonly SegmentLinks _oldLinks = new(0, default);
        private byte[] _oldNames = [];
        private byte[] _oldLinkBytes = [];

        /// <summary>Names must be added in record order.</summary>
        public void Add(uint record, bool isDirectory, uint parent, ReadOnlySpan<char> name)
        {
            MakeRoom(name.Length * NameCodec.MaxBytesPerChar + 1);
            _length += NameCodec.Encode(name, _names.AsSpan(_length));
            _names[_length++] = 0;
            AddLink(record, isDirectory, parent);
        }

        /// <summary>Adds a name taken from another segment, with its final 0.</summary>
        public void AddEncoded(uint record, bool isDirectory, uint parent, ReadOnlySpan<byte> name, bool isNoise)
        {
            if (isNoise)
                _noise.Add(_records.Count);

            MakeRoom(name.Length);
            name.CopyTo(_names.AsSpan(_length));
            _length += name.Length;
            AddLink(record, isDirectory, parent);
        }

        private void MakeRoom(int bytes)
        {
            int needed = _length + bytes;
            if (needed > _names.Length)
                Array.Resize(ref _names, Math.Max(needed, _names.Length * 2));
        }

        private void AddLink(uint record, bool isDirectory, uint parent)
        {
            if (isDirectory)
                _folders.Add(_records.Count);
            _records.Add(SegmentLinks.PackRecord(record, isDirectory));
            _parents.Add(parent);
        }

        /// <summary>Space for the names of the segment being replaced. It may be longer than requested.</summary>
        public byte[] OldNames(int length) => Reserve(ref _oldNames, length);

        /// <summary>The links of the segment being replaced. They are valid until the next call.</summary>
        public SegmentLinks OldLinks(int count, ReadOnlySpan<byte> packed, int length)
        {
            Span<byte> links = Reserve(ref _oldLinkBytes, length).AsSpan(0, length);
            Decompress(packed, links);
            _oldLinks.Load(count, links);
            return _oldLinks;
        }

        public Segment Build()
        {
            Reserve(ref _links, _records.Count * SegmentLinks.MaxBytesPerName);
            int linksLength = SegmentLinks.Encode(_records, _parents, _links);

            Segment segment = new(
                _records.Count,
                Compress(_names.AsSpan(0, _length), ref _packedNames), _length,
                Compress(_links.AsSpan(0, linksLength), ref _packedLinks), linksLength,
                _noise, _folders);

            _records.Clear();
            _parents.Clear();
            _noise.Clear();
            _folders.Clear();
            _length = 0;
            return segment;
        }

        private static ReadOnlySpan<byte> Compress(ReadOnlySpan<byte> data, ref byte[] buffer)
        {
            Reserve(ref buffer, BrotliEncoder.GetMaxCompressedLength(data.Length));
            if (!BrotliEncoder.TryCompress(data, buffer, out int written, CompressionQuality, CompressionWindow))
                throw new InvalidOperationException("Could not compress an index segment");
            return buffer.AsSpan(0, written);
        }

        private static byte[] Reserve(ref byte[] buffer, int length) => buffer.Length >= length ? buffer : buffer = new byte[length + length / 4];
    }
}
