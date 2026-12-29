namespace QuickSearch;

/// <summary>Icon sizes Windows already has, with their number in SHGetImageList.</summary>
internal enum IconSize { Large = 0, Small = 1, Huge = 2 }

/// <summary>
/// Icons of files and applications. They are identified by their position in the system's icon lists, so
/// the window does not store any images of its own.
/// </summary>
internal sealed unsafe class ShellIcons
{
    private const uint SystemIconIndex = 0x4000, SmallIcon = 0x1, UseAttributes = 0x10, FromItemList = 0x8;
    private const uint DirectoryAttribute = 0x10, NormalAttribute = 0x80;

    private static readonly Dictionary<IconSize, nint> Lists = [];

    private readonly Dictionary<string, int> _known = new(StringComparer.OrdinalIgnoreCase);

    /// <summary>Only from the window's thread.</summary>
    public static void Draw(Graphics graphics, int icon, IconSize size, int x, int y)
    {
        const uint transparent = 1;
        nint list = List(size);
        nint target = graphics.GetHdc();
        Native.DrawImage(list, icon, target, x, y, transparent);
        graphics.ReleaseHdc(target);
    }

    public static int PixelSize(IconSize size) => Native.GetIconSize(List(size), out int width, out _) ? width : 16;

    private static nint List(IconSize size)
    {
        if (Lists.TryGetValue(size, out nint list))
            return list;
        Guid imageList = new("46EB5926-582E-4017-9FDF-E8998DAA0950"); // IImageList
        Native.GetImageList((int)size, &imageList, out list);
        return Lists[size] = list;
    }

    public int ForFile(string path, bool isFolder)
    {
        string extension = isFolder ? "\\" : Path.GetExtension(path);
        // These files carry their own icon; the rest share their extension's.
        bool ownIcon = !isFolder && extension.ToLowerInvariant() is ".exe" or ".lnk" or ".ico" or ".url";
        string key = ownIcon ? path : extension;
        if (_known.TryGetValue(key, out int index))
            return index;

        Native.ShellFileInfo info = default;
        uint size = (uint)sizeof(Native.ShellFileInfo);
        nint found = ownIcon ? Native.GetFileInfo(path, 0, &info, size, SystemIconIndex | SmallIcon) : 0;
        if (found == 0)
        {
            uint attributes = isFolder ? DirectoryAttribute : NormalAttribute;
            Native.GetFileInfo("x" + extension, attributes, &info, size, SystemIconIndex | SmallIcon | UseAttributes);
        }
        return _known[key] = info.IconIndex;
    }

    public int ForApp(string launchName)
    {
        if (_known.TryGetValue(launchName, out int index))
            return index;

        Native.ShellFileInfo info = default;
        if (Native.ParseDisplayName(launchName, 0, out nint itemList, 0, null) == 0)
        {
            Native.GetFileInfo(itemList, 0, &info, (uint)sizeof(Native.ShellFileInfo), SystemIconIndex | SmallIcon | FromItemList);
            System.Runtime.InteropServices.Marshal.FreeCoTaskMem(itemList);
        }
        return _known[launchName] = info.IconIndex;
    }
}
