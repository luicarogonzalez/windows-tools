using System.Diagnostics;
using System.IO.Enumeration;

namespace QuickSearch;

/// <summary>Measures speed and checks the index against what Windows reports.</summary>
internal static class Checks
{
    private const int SearchRuns = 50;
    private const int MaxExamples = 10;

    public static int Measure(char drive, string text)
    {
        VolumeIndex index = BuildAndDescribe(drive);

        double[] times = new double[SearchRuns];
        int found = 0;
        for (int i = 0; i < SearchRuns; i++)
        {
            long start = Stopwatch.GetTimestamp();
            SearchResult result = index.Search(new NameQuery(text));
            times[i] = Stopwatch.GetElapsedTime(start).TotalMilliseconds;
            found = result.Counts.Sum();
        }
        double first = times[0];
        Array.Sort(times);
        Console.WriteLine($"Search for \"{text}\" with the paths of the best ones: {found:N0} results | first {first:N1} ms | median of {SearchRuns}: {times[SearchRuns / 2]:N1} ms");
        Console.WriteLine($"Program memory after searching: {Memory.TrimAndMeasure() / 1048576.0:N0} MB");
        return 0;
    }

    /// <summary>How long a search takes without an index: opening the folders one by one and looking at their names.</summary>
    public static int MeasureWalk(char drive, string text)
    {
        bool wildcard = text.AsSpan().IndexOfAny('*', '?') >= 0;
        string pattern = wildcard ? text : $"*{text}*";
        long start = Stopwatch.GetTimestamp();
        int found = List($@"{drive}:\", recurse: true, (ref FileSystemEntry e) => FileSystemName.MatchesSimpleExpression(pattern, e.FileName)).Count();
        Console.WriteLine($"Folder by folder: {found:N0} results | {Stopwatch.GetElapsedTime(start).TotalMilliseconds:N0} ms");
        return 0;
    }

    /// <summary>Returns 0 only if the index has everything Windows sees, except what changed during the test.</summary>
    public static int Verify(char drive)
    {
        // NTFS may take a few seconds to write newly created files to disk.
        DateTime recent = DateTime.Now.AddMinutes(-1);
        VolumeIndex index = BuildAndDescribe(drive);

        HashSet<string> visible = ListEverything(drive);
        HashSet<string> indexed = new(index.AllPaths(), StringComparer.Ordinal);

        List<string> missing = visible.Where(p => !indexed.Contains(p)).ToList();
        List<string> extra = indexed.Where(p => !visible.Contains(p)).ToList();
        Console.WriteLine($"Windows sees {visible.Count:N0} | index {indexed.Count:N0} | in both {visible.Count - missing.Count:N0} | repeated paths {index.Count - indexed.Count:N0}");

        // A single query per file: if it was deleted, Windows reports the year 1601.
        int deleted = 0, created = 0;
        missing.RemoveAll(p =>
        {
            DateTime creation = File.GetCreationTime(p);
            if (creation.Year <= 1601) deleted++;
            else if (creation >= recent) created++;
            else return false;
            return true;
        });
        Console.WriteLine($"Missing from the index: {created:N0} created during the test, {deleted:N0} already deleted, {missing.Count:N0} unexplained");
        foreach (string path in missing.Take(MaxExamples))
            Console.WriteLine($"  {path}");

        // What the walk could not see is grouped by the last visible folder of each path.
        Console.WriteLine($"Only in the index: {extra.Count:N0}, grouped by the folder where Windows stopped seeing");
        foreach (var group in extra.GroupBy(p => LastVisibleFolder(p, visible)).OrderByDescending(g => g.Count()).Take(MaxExamples))
            Console.WriteLine($"  {group.Count(),8:N0}  {group.Key}   e.g. {group.First()}");

        return missing.Count == 0 ? 0 : 1;
    }

    private static VolumeIndex BuildAndDescribe(char drive)
    {
        VolumeIndex index = new(drive);
        Console.WriteLine($"{index.Drive}: {index.Count:N0} names | MFT {index.MftBytes / 1048576.0:N0} MB in {index.MftRuns} runs | unreadable records {index.Unreadable:N0}");
        Console.WriteLine($"Index ready in {index.BuildTime.TotalMilliseconds:N0} ms | index {index.MemoryBytes / 1048576.0:N1} MB | whole program {Memory.TrimAndMeasure() / 1048576.0:N0} MB");
        return index;
    }

    private static string LastVisibleFolder(string path, HashSet<string> visible)
    {
        string? folder = Path.GetDirectoryName(path);
        while (folder is { Length: > 3 } && !visible.Contains(folder))
            folder = Path.GetDirectoryName(folder);
        return folder ?? path;
    }

    /// <summary>Everything Windows allows seeing on the drive, walking many folders at once.</summary>
    private static HashSet<string> ListEverything(char drive)
    {
        HashSet<string> all = new(StringComparer.Ordinal);
        List<string> folders = [$@"{drive}:\"];
        while (folders.Count > 0)
        {
            List<string> next = [];
            Parallel.ForEach(folders, folder =>
            {
                List<string> subfolders = [];
                List<string> entries;
                try
                {
                    entries = List(folder, recurse: false, (ref FileSystemEntry e) =>
                    {
                        if (IsRealFolder(ref e))
                            subfolders.Add(e.ToFullPath());
                        return true;
                    }).ToList();
                }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException)
                {
                    return; // deleted during the walk, or Windows does not allow opening it
                }
                lock (all)
                {
                    all.UnionWith(entries);
                    next.AddRange(subfolders);
                }
            });
            folders = next;
        }
        return all;
    }

    /// <summary>Includes hidden and system files, and does not enter links to other folders so nothing is counted twice.</summary>
    private static FileSystemEnumerable<string> List(string folder, bool recurse, FileSystemEnumerable<string>.FindPredicate include)
    {
        EnumerationOptions options = new()
        {
            RecurseSubdirectories = recurse,
            IgnoreInaccessible = true,
            AttributesToSkip = 0,
        };
        return new FileSystemEnumerable<string>(folder, (ref FileSystemEntry e) => e.ToFullPath(), options)
        {
            ShouldIncludePredicate = include,
            ShouldRecursePredicate = IsRealFolder,
        };
    }

    private static bool IsRealFolder(ref FileSystemEntry entry) =>
        entry.IsDirectory && (entry.Attributes & FileAttributes.ReparsePoint) == 0;
}
