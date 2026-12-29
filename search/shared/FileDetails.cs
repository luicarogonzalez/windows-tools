namespace QuickSearch;

/// <summary>A result's date and size. They are not in the index: Windows is asked for them when showing it.</summary>
internal readonly record struct FileDetails(DateTime Modified, long? Size)
{
    /// <summary>null if it was deleted after the disk was read or if Windows does not allow seeing it.</summary>
    public static FileDetails? Read(string path)
    {
        try
        {
            FileInfo file = new(path);
            if ((int)file.Attributes == -1)
                return null;
            bool isDirectory = (file.Attributes & FileAttributes.Directory) != 0;
            return new FileDetails(file.LastWriteTime, isDirectory ? null : file.Length);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    public string FormatSize() => Size switch
    {
        null => "",
        < 1L << 10 => $"{Size} B",
        < 1L << 20 => $"{Size / 1024.0:N0} KB",
        < 1L << 30 => $"{Size / 1048576.0:N1} MB",
        _ => $"{Size / 1073741824.0:N1} GB",
    };
}
