namespace QuickSearch;

/// <summary>The folder the search is limited to, identified the way the index does.</summary>
internal sealed record FolderScope(string Path, char Drive, uint Record)
{
    private const uint ShareAll = 7, OpenExisting = 3, BackupSemantics = 0x02000000;

    /// <summary>null if the folder does not exist or is not on a local disk.</summary>
    public static unsafe FolderScope? Open(string path)
    {
        path = path.Trim('"'); // "%V" with the root of a disk arrives as C:"
        if (path.EndsWith(':'))
            path += '\\';

        using var handle = Native.CreateFile(path, 0, ShareAll, 0, OpenExisting, BackupSemantics, 0);
        Native.FileInformation information;
        if (handle.IsInvalid || !Native.GetFileInformationByHandle(handle, &information))
            return null;

        // The real path, in case it was reached through a link to another disk: \\?\C:\folder
        const int maxLength = 32768;
        char[] buffer = new char[maxLength];
        uint length;
        fixed (char* p = buffer)
            length = Native.GetFinalPathNameByHandle(handle, p, maxLength, 0);
        ReadOnlySpan<char> real = buffer.AsSpan(0, (int)Math.Min(length, maxLength));
        if (real.Length < 7 || !real.StartsWith(@"\\?\") || real[5] != ':')
            return null;

        return new FolderScope(real[4..].ToString(), char.ToUpperInvariant(real[4]), information.IndexLow);
    }
}
