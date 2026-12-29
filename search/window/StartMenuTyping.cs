using System.Runtime.InteropServices;

namespace QuickSearch;

/// <summary>
/// Makes typing with the Start menu open begin a search, as with Windows Search. It listens to the keyboard
/// only while Start is in the foreground: the rest of the time nothing that reads what is typed is installed.
/// <para>
/// Windows does not let another window come in front of Start, so the first key asks Start to close. During the
/// milliseconds that takes, keys are still held back, so that they do not end up in the program that was behind.
/// </para>
/// </summary>
internal sealed unsafe partial class StartMenuTyping : IDisposable
{
    private const string StartMenuProgram = @"\StartMenuExperienceHost.exe";

    // Windows only keeps the pointer, so the delegates must live as long as the hooks.
    private readonly ForegroundCallback _onForeground;
    private readonly KeyCallback _onKey;
    private readonly nint _foregroundHook;
    private readonly System.Windows.Forms.Timer _giveUp = new() { Interval = 1000 };
    private readonly List<(uint Key, uint ScanCode)> _typed = [];
    private nint _keyHook;

    /// <summary>
    /// Something was typed in Start and it has now closed. The search window has to be shown and then the typed text
    /// requested with <see cref="TakeTyped"/>. The argument is the screen Start was on.
    /// </summary>
    public event Action<Screen>? SearchStarted;

    private Screen? _startScreen; // not null while waiting for Start to close

    /// <summary>Must be created on the window's thread, which is the one that receives the events.</summary>
    public StartMenuTyping()
    {
        const uint foregroundChanged = 3;
        _onForeground = (_, _, window, _, _, _, _) => OnForeground(window);
        _onKey = OnKey;
        _foregroundHook = SetWinEventHook(foregroundChanged, foregroundChanged, 0, Marshal.GetFunctionPointerForDelegate(_onForeground), 0, 0, 0);
        _giveUp.Tick += (_, _) => StartSearch(); // Start did not report that it closed: search anyway
    }

    public bool IsListening => _keyHook != 0;

    /// <summary>Returns the typed keys and stops holding back the next ones, which now reach the window by themselves.</summary>
    public List<(uint Key, uint ScanCode)> TakeTyped()
    {
        List<(uint, uint)> typed = [.. _typed];
        _typed.Clear();
        Listen(IsStartMenu(GetForegroundWindow()));
        return typed;
    }

    public void Dispose()
    {
        _giveUp.Dispose();
        Listen(false);
        UnhookWinEvent(_foregroundHook);
    }

    private void OnForeground(nint window)
    {
        bool isStartMenu = IsStartMenu(window);
        if (_startScreen is null)
            Listen(isStartMenu);
        else if (!isStartMenu)
            StartSearch();
    }

    private void StartSearch()
    {
        _giveUp.Stop();
        if (_startScreen is { } screen)
        {
            _startScreen = null;
            SearchStarted?.Invoke(screen);
        }
    }

    private void Listen(bool listen)
    {
        const int lowLevelKeyboard = 13;
        if (listen == IsListening)
            return;
        if (listen)
        {
            _keyHook = SetWindowsHookEx(lowLevelKeyboard, Marshal.GetFunctionPointerForDelegate(_onKey), GetModuleHandle(null), 0);
        }
        else
        {
            UnhookWindowsHookEx(_keyHook);
            _keyHook = 0;
        }
    }

    private nint OnKey(int code, nint message, KeyInfo* key)
    {
        const int keyDown = 0x0100;
        return code == 0 && message == keyDown && Accept(key->Key, key->ScanCode)
            ? 1 // nobody else sees it
            : CallNextHookEx(0, code, message, (nint)key);
    }

    private bool Accept(uint key, uint scanCode)
    {
        const uint backspace = 8, space = 0x20;
        bool hasStarted = _typed.Count > 0;
        if (!Writes(key) && !(hasStarted && (key is backspace or space)))
            return false;

        if (!hasStarted)
        {
            nint start = GetForegroundWindow();
            if (!IsStartMenu(start))
                return false;

            // The same command that opens Start closes it if it is already open.
            const int systemCommand = 0x0112, taskList = 0xF130;
            _startScreen = Screen.FromHandle(start);
            Native.PostMessage(FindWindow("Shell_TrayWnd", null), systemCommand, taskList, 0);
            _giveUp.Start();
        }
        _typed.Add((key, scanCode));
        return true;
    }

    /// <summary>
    /// Letters, numbers and symbols, including accents. The arrows, Enter, Escape, the space bar and
    /// combinations with Ctrl, Alt or Windows still belong to Start.
    /// </summary>
    private static bool Writes(uint key)
    {
        const uint toCharacter = 2, accentFlag = 0x80000000;
        const int control = 0x11, alt = 0x12, leftWindows = 0x5B, rightWindows = 0x5C;
        uint character = MapVirtualKey(key, toCharacter) & ~accentFlag;
        return character > ' ' && !IsDown(control) && !IsDown(alt) && !IsDown(leftWindows) && !IsDown(rightWindows);
    }

    private static bool IsDown(int key) => GetAsyncKeyState(key) < 0;

    private static bool IsStartMenu(nint window)
    {
        const uint queryLimitedInformation = 0x1000;
        const int maxPath = 1024;
        if (window == 0 || GetWindowThreadProcessId(window, out uint processId) == 0)
            return false;

        nint process = OpenProcess(queryLimitedInformation, false, processId);
        if (process == 0)
            return false;
        char* path = stackalloc char[maxPath];
        uint length = maxPath;
        bool found = QueryFullProcessImageName(process, 0, path, ref length);
        CloseHandle(process);
        return found && new ReadOnlySpan<char>(path, (int)length).EndsWith(StartMenuProgram, StringComparison.OrdinalIgnoreCase);
    }

    private delegate void ForegroundCallback(nint hook, uint change, nint window, int item, int child, uint thread, uint time);

    private delegate nint KeyCallback(int code, nint message, KeyInfo* key);

    [StructLayout(LayoutKind.Sequential)]
    private struct KeyInfo
    {
        public uint Key, ScanCode, Flags, Time;
        public nint Extra;
    }

    [LibraryImport("user32.dll")]
    private static partial nint SetWinEventHook(uint first, uint last, nint module, nint callback, uint process, uint thread, uint flags);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool UnhookWinEvent(nint hook);

    [LibraryImport("user32.dll", EntryPoint = "SetWindowsHookExW")]
    private static partial nint SetWindowsHookEx(int type, nint callback, nint module, uint thread);

    [LibraryImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool UnhookWindowsHookEx(nint hook);

    [LibraryImport("user32.dll")]
    private static partial nint CallNextHookEx(nint hook, int code, nint message, nint key);

    [LibraryImport("user32.dll")]
    private static partial short GetAsyncKeyState(int key);

    [LibraryImport("user32.dll", EntryPoint = "MapVirtualKeyW")]
    private static partial uint MapVirtualKey(uint key, uint conversion);

    [LibraryImport("user32.dll")]
    private static partial nint GetForegroundWindow();

    [LibraryImport("user32.dll", EntryPoint = "FindWindowW", StringMarshalling = StringMarshalling.Utf16)]
    private static partial nint FindWindow(string className, string? title);

    [LibraryImport("user32.dll")]
    private static partial uint GetWindowThreadProcessId(nint window, out uint process);

    [LibraryImport("kernel32.dll", EntryPoint = "GetModuleHandleW", StringMarshalling = StringMarshalling.Utf16)]
    private static partial nint GetModuleHandle(string? name);

    [LibraryImport("kernel32.dll")]
    private static partial nint OpenProcess(uint access, [MarshalAs(UnmanagedType.Bool)] bool inherit, uint process);

    [LibraryImport("kernel32.dll", EntryPoint = "QueryFullProcessImageNameW")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool QueryFullProcessImageName(nint process, uint flags, char* path, ref uint length);

    [LibraryImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool CloseHandle(nint handle);
}
