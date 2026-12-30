using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using Microsoft.Win32;

namespace QuickSearch;

/// <summary>Something an application offers to open: a project, a document or a task such as "New window".</summary>
/// <param name="Hint">To tell apart two with the same name; usually the path. It may be empty.</param>
/// <param name="Folder">Working folder; empty if it does not matter.</param>
internal sealed record JumpItem(string Name, string Hint, int Icon, string File, string Arguments, string Folder);

internal sealed record JumpGroup(string Title, List<JumpItem> Items);

/// <summary>
/// The same thing Windows shows when right-clicking an application on the taskbar. Each application
/// leaves its list in a file whose name comes from its identifier. The ones that do not build one use the
/// list of recent documents that Windows keeps.
/// </summary>
internal sealed class JumpLists(ShellIcons icons)
{
    private const int MaxItems = 12;
    private const string AdvancedKey = @"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced";

    private static readonly Guid LinkClass = new("00021401-0000-0000-C000-000000000046"), ItemClass = new("9AC9FBE1-E0A2-4AD6-B4EE-E212013EA917");
    private static readonly PropertyKey TitleKey = new(new("F29F85E0-4FF9-1068-AB91-08002B27B3D9"), 2);
    private static readonly PropertyKey SeparatorKey = new(new("9F4C2855-9F79-4B39-A8D0-E1D42DE1D5F3"), 6);
    private static readonly PropertyKey TargetKey = new(new("B9B4B3FC-2B51-4A42-B5D8-324146AFCF25"), 2);

    /// <summary>Must be called from an STA thread.</summary>
    public List<JumpGroup> Read(string launchName)
    {
        List<JumpGroup> groups = [], tasks = [];
        try
        {
            string program = ProgramOf(launchName);
            // For one that came from its shortcut, the program's path: it is what Windows uses if there is no identifier.
            string appId = launchName.StartsWith(AppCatalog.LaunchPrefix, StringComparison.Ordinal) ? launchName[AppCatalog.LaunchPrefix.Length..] : program;
            if (!ReadCustom(appId, program, groups, tasks))
                AddDocuments(appId, program, frequent: false, groups);
        }
        catch (Exception e) when (e is COMException or IOException or UnauthorizedAccessException or InvalidCastException or ArgumentException)
        {
            // A damaged list is shown as far as it could be read.
        }
        if (Registry.GetValue(AdvancedKey, "Start_TrackDocs", 1) is 0)
            groups.Clear(); // Settings say not to show recent items
        groups.AddRange(tasks);
        groups.RemoveAll(group => group.Items.Count == 0);
        return groups;
    }

    /// <summary>The name Windows gives the file: a CRC-64 checksum of the uppercase identifier.</summary>
    internal static string FileNameOf(string appId)
    {
        const ulong polynomial = 0x92C64265D32139A4;
        ulong sum = ulong.MaxValue;
        foreach (byte value in MemoryMarshal.AsBytes(appId.ToUpperInvariant().AsSpan()))
        {
            sum ^= value;
            for (int bit = 0; bit < 8; bit++)
                sum = (sum & 1) != 0 ? (sum >> 1) ^ polynomial : sum >> 1;
        }
        return sum.ToString("x");
    }

    /// <summary>Returns false if the application did not build a list of its own.</summary>
    private bool ReadCustom(string appId, string program, List<JumpGroup> groups, List<JumpGroup> tasks)
    {
        const int version = 2, ownCategory = 0, knownCategory = 1, taskCategory = 2, frequent = 1;
        string path = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Recent), "CustomDestinations", FileNameOf(appId) + ".customDestinations-ms");
        if (!File.Exists(path))
            return false;
        byte[] content = File.ReadAllBytes(path);
        IStream stream = SHCreateMemStream(content, content.Length) ?? throw new IOException();
        if (ReadNumber(stream) != version)
            return false;
        int categories = ReadNumber(stream);
        ReadNumber(stream);
        if (categories <= 0)
            return false;

        for (int i = 0; i < categories; i++)
        {
            switch (ReadNumber(stream))
            {
                case ownCategory:
                    int length = BitConverter.ToUInt16(ReadBytes(stream, 2));
                    string title = System.Text.Encoding.Unicode.GetString(ReadBytes(stream, length * 2));
                    JumpGroup own = new(Resolve(title), []);
                    groups.Add(own); // before reading it, in case it is cut off halfway
                    ReadEntries(stream, program, own.Items);
                    break;
                case knownCategory:
                    AddDocuments(appId, program, ReadNumber(stream) == frequent, groups);
                    break;
                case taskCategory:
                    JumpGroup own2 = new("Tasks", []);
                    tasks.Add(own2);
                    ReadEntries(stream, program, own2.Items);
                    break;
                default:
                    return true; // an unknown type: there is no telling where the next one starts
            }
            ReadNumber(stream); // the end mark
        }
        return true;
    }

    private void ReadEntries(IStream stream, string program, List<JumpItem> items)
    {
        int count = ReadNumber(stream);
        for (int i = 0; i < count; i++)
        {
            // The file says which object to create. Only the two that belong here are accepted.
            Guid type = new(ReadBytes(stream, 16));
            if (type != LinkClass && type != ItemClass)
                throw new IOException();
            object entry = Activator.CreateInstance(Type.GetTypeFromCLSID(type, throwOnError: true)!)!;
            ((IPersistStream)entry).Load(stream);
            Add(entry, program, items);
        }
    }

    private void AddDocuments(string appId, string program, bool frequent, List<JumpGroup> groups)
    {
        IApplicationDocumentLists lists = (IApplicationDocumentLists)new ApplicationDocumentLists();
        lists.SetAppID(appId);
        Guid arrayId = typeof(IObjectArray).GUID, unknownId = new("00000000-0000-0000-C000-000000000046");
        if (lists.GetList(frequent ? 1 : 0, MaxItems, ref arrayId, out IObjectArray? found) != 0 || found is null)
            return;
        JumpGroup group = new(frequent ? "Frequent" : "Recent", []);
        groups.Add(group);
        uint count = found.GetCount();
        for (uint i = 0; i < count; i++)
            Add(found.GetAt(i, ref unknownId), program, group.Items);
    }

    private void Add(object entry, string program, List<JumpItem> items)
    {
        if (items.Count < MaxItems && (entry is IShellLink link ? FromLink(link) : entry is IShellItem2 item ? FromDocument(item, program) : null) is { } added)
            items.Add(added);
        Marshal.ReleaseComObject(entry);
    }

    private JumpItem? FromLink(IShellLink link)
    {
        const int maxPath = 1024, maxArguments = 4096;
        char[] text = new char[maxArguments];
        string Text() => new string(text).Split('\0')[0];

        IPropertyStore properties = (IPropertyStore)link;
        if (Property(properties, SeparatorKey) is "1" or "-1" or "True")
            return null;
        link.GetPath(text, maxPath, 0, 0);
        string file = Text();
        if (!Path.IsPathFullyQualified(file))
            return null; // it is neither a program nor a file but, for example, a task of a Store app
        link.GetArguments(text, maxArguments);
        string arguments = Text();
        link.GetWorkingDirectory(text, maxPath);
        string folder = Text();
        link.GetDescription(text, maxPath);
        string description = Resolve(Text());
        link.GetIconLocation(text, maxPath, out int iconIndex);
        string iconFile = Environment.ExpandEnvironmentVariables(Text());

        string title = Resolve(Property(properties, TitleKey));
        string name = title.Length > 0 ? title : description.Length > 0 ? description : Path.GetFileNameWithoutExtension(file);
        int icon = iconFile.Length > 0 ? Shell_GetCachedImageIndex(iconFile, iconIndex, 0) : -1;
        return new JumpItem(name, description == name ? "" : description, icon >= 0 ? icon : icons.ForFile(file, isFolder: false), file, arguments, folder);
    }

    private JumpItem? FromDocument(IShellItem2 item, string program)
    {
        const uint fileSystemPath = 0x80058000, normalName = 0;
        if (item.GetDisplayName(fileSystemPath, out string? path) != 0 || path is null)
            return null;
        item.GetDisplayName(normalName, out string? name);
        int icon = icons.ForFile(path, Directory.Exists(path));
        string hint = Path.GetDirectoryName(path) ?? "";
        // With the list's program, which may not be the one that opens that type of file by default.
        return program.Length > 0
            ? new JumpItem(name ?? path, hint, icon, program, $"\"{path}\"", "")
            : new JumpItem(name ?? path, hint, icon, path, "", "");
    }

    /// <summary>The application's executable, or empty if it is a Store app.</summary>
    private static string ProgramOf(string launchName)
    {
        Guid itemId = typeof(IShellItem2).GUID;
        if (SHCreateItemFromParsingName(launchName, 0, ref itemId, out IShellItem2? item) != 0 || item is null)
            return "";
        PropertyKey key = TargetKey;
        string program = item.GetString(ref key, out string? target) == 0 && target is not null && File.Exists(target) ? target : "";
        Marshal.ReleaseComObject(item);
        return program;
    }

    private static string Property(IPropertyStore properties, PropertyKey key)
    {
        PropVariant value = default;
        if (properties.GetValue(ref key, ref value) != 0)
            return "";
        string text = PropVariantToStringAlloc(ref value, out string? result) == 0 ? result ?? "" : "";
        PropVariantClear(ref value);
        return text;
    }

    /// <summary>Some texts come as "@file.dll,-123", so that Windows shows them in the user's language.</summary>
    private static string Resolve(string text)
    {
        if (!text.StartsWith('@'))
            return text;
        char[] result = new char[512];
        return SHLoadIndirectString(text, result, result.Length, 0) == 0 ? new string(result).Split('\0')[0] : "";
    }

    private static int ReadNumber(IStream stream) => BitConverter.ToInt32(ReadBytes(stream, 4));

    private static unsafe byte[] ReadBytes(IStream stream, int count)
    {
        byte[] bytes = new byte[count];
        int read = 0;
        stream.Read(bytes, count, (nint)(&read));
        return read == count ? bytes : throw new IOException();
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    private struct PropertyKey(Guid format, int id)
    {
        public Guid Format = format;
        public int Id = id;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PropVariant
    {
        public ushort Type, Reserved1, Reserved2, Reserved3;
        public nint Value, Extra;
    }

    [ComImport, Guid("86BEC222-30F2-47E0-9F25-60D11CD75C28")]
    private class ApplicationDocumentLists;

    [ComImport, Guid("3C594F9F-9F30-47A1-979A-C9E83D3D0A06"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IApplicationDocumentLists
    {
        void SetAppID([MarshalAs(UnmanagedType.LPWStr)] string id);
        [PreserveSig] int GetList(int kind, uint count, ref Guid type, out IObjectArray? found);
    }

    [ComImport, Guid("92CA9DCD-5622-4BBA-A805-5E9F541BD8C9"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IObjectArray
    {
        uint GetCount();
        [return: MarshalAs(UnmanagedType.IUnknown)] object GetAt(uint index, ref Guid type);
    }

    [ComImport, Guid("00000109-0000-0000-C000-000000000046"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IPersistStream
    {
        void GetClassID(out Guid type);
        [PreserveSig] int IsDirty();
        void Load(IStream stream);
    }

    [ComImport, Guid("886D8EEB-8CF2-4446-8D02-CDBA1DBDCF99"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IPropertyStore
    {
        void GetCount(out uint count);
        void GetAt(uint index, out PropertyKey key);
        [PreserveSig] int GetValue(ref PropertyKey key, ref PropVariant value);
    }

    [ComImport, Guid("000214F9-0000-0000-C000-000000000046"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IShellLink
    {
        [PreserveSig] int GetPath([Out, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 1)] char[] text, int length, nint findData, uint flags);
        void GetIDList(out nint list);
        void SetIDList(nint list);
        [PreserveSig] int GetDescription([Out, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 1)] char[] text, int length);
        void SetDescription([MarshalAs(UnmanagedType.LPWStr)] string text);
        [PreserveSig] int GetWorkingDirectory([Out, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 1)] char[] text, int length);
        void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string text);
        [PreserveSig] int GetArguments([Out, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 1)] char[] text, int length);
        void SetArguments([MarshalAs(UnmanagedType.LPWStr)] string text);
        void GetHotkey(out short key);
        void SetHotkey(short key);
        void GetShowCmd(out int command);
        void SetShowCmd(int command);
        [PreserveSig] int GetIconLocation([Out, MarshalAs(UnmanagedType.LPArray, SizeParamIndex = 1)] char[] text, int length, out int index);
    }

    [ComImport, Guid("7E9FB0D3-919F-4307-AB2E-9B1860310C93"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IShellItem2
    {
        void BindToHandler();
        void GetParent();
        [PreserveSig] int GetDisplayName(uint form, [MarshalAs(UnmanagedType.LPWStr)] out string? name);
        void GetAttributes();
        void Compare();
        void GetPropertyStore();
        void GetPropertyStoreWithCreateObject();
        void GetPropertyStoreForKeys();
        void GetPropertyDescriptionList();
        void Update();
        void GetProperty();
        void GetCLSID();
        void GetFileTime();
        void GetInt32();
        [PreserveSig] int GetString(ref PropertyKey key, [MarshalAs(UnmanagedType.LPWStr)] out string? value);
    }

    [DllImport("shlwapi.dll")]
    private static extern IStream? SHCreateMemStream(byte[] content, int length);

    [DllImport("shlwapi.dll", CharSet = CharSet.Unicode)]
    private static extern int SHLoadIndirectString(string source, [Out] char[] result, int length, nint reserved);

    [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
    private static extern int SHCreateItemFromParsingName(string name, nint context, ref Guid type, out IShellItem2? item);

    [DllImport("shell32.dll", CharSet = CharSet.Unicode, EntryPoint = "Shell_GetCachedImageIndexW")]
    private static extern int Shell_GetCachedImageIndex(string file, int index, uint flags);

    [DllImport("propsys.dll", CharSet = CharSet.Unicode)]
    private static extern int PropVariantToStringAlloc(ref PropVariant value, [MarshalAs(UnmanagedType.LPWStr)] out string? text);

    [DllImport("ole32.dll")]
    private static extern int PropVariantClear(ref PropVariant value);
}
