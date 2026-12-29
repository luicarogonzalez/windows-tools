using System.Diagnostics;
using System.Text;

namespace QuickSearch;

internal static class Interactive
{
    private const int MaxShown = 20;

    public static int Run(IEnumerable<char> drives)
    {
        // So that accented letters can be typed: the console only delivers them correctly in UTF-16.
        Console.InputEncoding = Console.IsInputRedirected ? new UTF8Encoding(false) : Encoding.Unicode;

        // One task per drive: they are usually different disks, and this way they do not wait for each other.
        Task<VolumeIndex>[] loading = drives.Select(d => Task.Factory.StartNew(() => new VolumeIndex(d), TaskCreationOptions.LongRunning)).ToArray();
        List<VolumeIndex> indexes = [];
        foreach (Task<VolumeIndex> task in loading)
        {
            VolumeIndex index = task.GetAwaiter().GetResult();
            indexes.Add(index);
            Console.WriteLine($"{index.Drive}: {index.Count:N0} names in {index.BuildTime.TotalMilliseconds:N0} ms");
        }
        Console.WriteLine($"Program memory: {Memory.TrimAndMeasure() / 1048576.0:N0} MB");

        Console.WriteLine("\nType part of a name, or a pattern such as *.pdf. Press Enter on an empty line to exit.");
        while (true)
        {
            Console.Write("\n> ");
            string? query = Console.ReadLine();
            if (string.IsNullOrWhiteSpace(query))
                return 0;
            Search(indexes, new NameQuery(query.Trim()));
            Memory.Trim(); // with the results already on screen, this pause goes unnoticed
        }
    }

    private static void Search(List<VolumeIndex> indexes, NameQuery query)
    {
        long start = Stopwatch.GetTimestamp();
        int total = 0;
        List<RankedPath> best = [];
        foreach (VolumeIndex index in indexes)
        {
            SearchResult result = index.Search(query);
            total += result.Counts.Sum();
            best.AddRange(result.Best);
        }
        List<string> paths = best.OrderBy(b => b.Score).Take(MaxShown).Select(b => b.Path).ToList();
        TimeSpan elapsed = Stopwatch.GetElapsedTime(start);

        foreach (string path in paths)
            Console.WriteLine(Describe(path));

        string more = total > paths.Count ? $" ({paths.Count} shown)" : "";
        Console.WriteLine($"{total:N0} results in {elapsed.TotalMilliseconds:N1} ms{more}");
    }

    private static string Describe(string path)
    {
        FileDetails? details = FileDetails.Read(path);
        return $"{details?.Modified,16:yyyy-MM-dd HH:mm}  {details?.FormatSize(),10}  {path}";
    }
}
