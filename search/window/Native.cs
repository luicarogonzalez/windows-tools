using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace QuickSearch;

/// <summary>Windows functions that .NET does not expose.</summary>
internal static unsafe partial class Native
{
    public const int WmHotKey = 0x0312;
    public const uint ModWin = 0x0008, ModNoRepeat = 0x4000;

    [LibraryImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool RegisterHotKey(nint window, int id, uint modifiers, uint key);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool UnregisterHotKey(nint window, int id);

    [LibraryImport("user32.dll", EntryPoint = "RegisterWindowMessageW", StringMarshalling = StringMarshalling.Utf16)]
    public static partial uint RegisterWindowMessage(string name);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool SetForegroundWindow(nint window);

    /// <summary>Lets the window that is already open come to the front when another instance asks it to.</summary>
    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool AllowSetForegroundWindow(int process);

    /// <summary>
    /// Windows only lets the program that received the person's last input come to the front. An empty mouse
    /// event, which neither moves nor presses anything, counts as such.
    /// </summary>
    public static void AllowTakingForeground()
    {
        const int inputSize = 40; // INPUT on 64 bits; all zeros is a mouse event with no effect
        byte* input = stackalloc byte[inputSize];
        new Span<byte>(input, inputSize).Clear();
        SendInput(1, input, inputSize);
    }

    [LibraryImport("user32.dll")]
    private static partial uint SendInput(uint count, byte* inputs, int size);

    [LibraryImport("user32.dll", EntryPoint = "PostMessageW")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool PostMessage(nint window, int message, nint wParam, nint lParam);

    [LibraryImport("user32.dll", EntryPoint = "SendMessageW", StringMarshalling = StringMarshalling.Utf16)]
    public static partial nint SendMessage(nint window, int message, nint wParam, string text);

    [LibraryImport("comctl32.dll", EntryPoint = "ImageList_Draw")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool DrawImage(nint imageList, int index, nint graphics, int x, int y, uint style);

    [LibraryImport("comctl32.dll", EntryPoint = "ImageList_GetIconSize")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool GetIconSize(nint imageList, out int width, out int height);

    /// <summary>Returns an IImageList, which also works as a classic image list.</summary>
    [LibraryImport("shell32.dll", EntryPoint = "SHGetImageList")]
    public static partial int GetImageList(int size, Guid* interfaceId, out nint imageList);

    [LibraryImport("shell32.dll", EntryPoint = "SHGetFileInfoW", StringMarshalling = StringMarshalling.Utf16)]
    public static partial nint GetFileInfo(string path, uint attributes, ShellFileInfo* info, uint size, uint flags);

    [LibraryImport("shell32.dll", EntryPoint = "SHGetFileInfoW")]
    public static partial nint GetFileInfo(nint itemList, uint attributes, ShellFileInfo* info, uint size, uint flags);

    [LibraryImport("shell32.dll", EntryPoint = "SHParseDisplayName", StringMarshalling = StringMarshalling.Utf16)]
    public static partial int ParseDisplayName(string name, nint context, out nint itemList, uint attributesIn, uint* attributesOut);

    [StructLayout(LayoutKind.Sequential)]
    public struct ShellFileInfo
    {
        public nint Icon;
        public int IconIndex;
        public uint Attributes;
        public fixed char DisplayName[260];
        public fixed char TypeName[80];
    }

    [LibraryImport("kernel32.dll", EntryPoint = "CreateFileW", SetLastError = true, StringMarshalling = StringMarshalling.Utf16)]
    public static partial SafeFileHandle CreateFile(
        string name, uint access, uint share, nint security, uint disposition, uint flags, nint template);

    [LibraryImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static partial bool GetFileInformationByHandle(SafeFileHandle handle, FileInformation* information);

    [LibraryImport("kernel32.dll", EntryPoint = "GetFinalPathNameByHandleW", SetLastError = true)]
    public static partial uint GetFinalPathNameByHandle(SafeFileHandle handle, char* path, uint length, uint flags);

    [StructLayout(LayoutKind.Sequential)]
    public struct FileInformation
    {
        public uint Attributes;
        public fixed uint Times[6];
        public uint VolumeSerial, SizeHigh, SizeLow, Links, IndexHigh, IndexLow;
    }
}
