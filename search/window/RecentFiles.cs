namespace QuickSearch;

/// <summary>Recently opened files, taken from the list Windows already keeps.</summary>
internal static class RecentFiles
{
    private const int Max = 10;

    public static IEnumerable<FileInfo> Get()
    {
        try
        {
            return new DirectoryInfo(Environment.GetFolderPath(Environment.SpecialFolder.Recent))
                .EnumerateFiles("*.lnk")
                .OrderByDescending(f => f.LastWriteTime)
                .Take(Max)
                .ToList();
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException)
        {
            return [];
        }
    }
}
