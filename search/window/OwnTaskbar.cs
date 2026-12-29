using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;

namespace QuickSearch;

/// <summary>
/// The Taskbar tool (..\taskbar), when it replaces Explorer. Without Explorer, Windows cannot open Store apps
/// or the files that open with them, such as photos: Taskbar has to be asked to do it.
/// </summary>
internal static unsafe partial class OwnTaskbar
{
    private const string ControlWindow = "TaskbarControl";

    /// <summary>Returns false if Taskbar is not running.</summary>
    public static bool Open(string target)
    {
        if (ProgramPath() is not { } program)
            return false;
        Native.AllowSetForegroundWindow(-1);
        try
        {
            using Process? process = Process.Start(new ProcessStartInfo(program, ["--open", target]));
            return process is not null;
        }
        catch (Win32Exception)
        {
            return false;
        }
    }

    private static string? ProgramPath()
    {
        const uint queryLimitedInformation = 0x1000;
        const int maxPath = 1024;
        nint window = FindWindow(ControlWindow, null);
        if (window == 0 || GetWindowThreadProcessId(window, out uint processId) == 0)
            return null;

        nint process = OpenProcess(queryLimitedInformation, false, processId);
        if (process == 0)
            return null;
        char* path = stackalloc char[maxPath];
        uint length = maxPath;
        bool found = QueryFullProcessImageName(process, 0, path, ref length);
        CloseHandle(process);
        return found ? new string(path, 0, (int)length) : null;
    }

    [LibraryImport("user32.dll", EntryPoint = "FindWindowW", StringMarshalling = StringMarshalling.Utf16)]
    private static partial nint FindWindow(string className, string? title);

    [LibraryImport("user32.dll")]
    private static partial uint GetWindowThreadProcessId(nint window, out uint processId);

    [LibraryImport("kernel32.dll")]
    private static partial nint OpenProcess(uint access, [MarshalAs(UnmanagedType.Bool)] bool inherit, uint processId);

    [LibraryImport("kernel32.dll", EntryPoint = "QueryFullProcessImageNameW")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool QueryFullProcessImageName(nint process, uint flags, char* path, ref uint length);

    [LibraryImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool CloseHandle(nint handle);
}
