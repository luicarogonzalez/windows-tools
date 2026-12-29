#include "watchdog.h"

namespace
{
constexpr wchar_t GuardianClass[] = L"TaskbarGuardian", ShellValue[] = L"Shell";
constexpr UINT ReturnMessage = WM_APP + 1;
constexpr DWORD CloseWait = 2000, ShutdownTick = 500, ExplorerWait = 20'000, ExplorerTick = 100;
/// The last stretch Windows leaves to applications: if someone cancels the sign-out, it is still alive.
constexpr DWORD LastToClose = 0x100;

void pump()
{
    for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);)
        DispatchMessageW(&message);
}
}

HANDLE openStoreHost()
{
    // It is recognized by the desktop window it creates, which has the same name as Explorer's.
    for (HWND desktop = nullptr; (desktop = FindWindowExW(nullptr, desktop, L"Progman", nullptr)) != nullptr;)
    {
        DWORD id = 0;
        GetWindowThreadProcessId(desktop, &id);
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, id);
        wchar_t path[MAX_PATH] = L"";
        DWORD length = ARRAYSIZE(path);
        if (process && QueryFullProcessImageNameW(process, 0, path, &length) && endsWith(path, StoreHost))
            return process;
        if (process)
            CloseHandle(process);
    }
    return nullptr;
}

void closeStoreHost()
{
    // With any other code, Windows thinks the desktop crashed and opens Explorer.
    constexpr UINT DesktopClosedOnPurpose = 1;
    if (const HANDLE host = openStoreHost())
    {
        TerminateProcess(host, DesktopClosedOnPurpose);
        WaitForSingleObject(host, CloseWait);
        CloseHandle(host);
    }
}

bool Patience::runsOut(ULONGLONG now)
{
    std::erase_if(failures_, [&](ULONGLONG failure) { return now - failure > Period; });
    failures_.push_back(now);
    return failures_.size() >= MaxFailures;
}

bool Guardian::activate() const
{
    wchar_t program[MAX_PATH];
    GetModuleFileNameW(nullptr, program, ARRAYSIZE(program));
    const std::wstring command = L"\"" + std::wstring(program) + L"\"";
    return RegSetKeyValueW(HKEY_CURRENT_USER, places_.shellKey.c_str(), ShellValue, REG_SZ, command.c_str(),
                           static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

void Guardian::deactivate() const { RegDeleteKeyValueW(HKEY_CURRENT_USER, places_.shellKey.c_str(), ShellValue); }

bool Guardian::askToReturn()
{
    const HWND running = FindWindowW(GuardianClass, nullptr);
    return running && PostMessageW(running, ReturnMessage, 0, 0);
}

LRESULT CALLBACK Guardian::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_HOTKEY || message == ReturnMessage)
        reinterpret_cast<Guardian*>(GetWindowLongPtrW(window, GWLP_USERDATA))->asked_ = true;
    return DefWindowProcW(window, message, wParam, lParam);
}

Guardian::Ending Guardian::watch(HINSTANCE instance)
{
    SetProcessShutdownParameters(LastToClose, 0);
    WNDCLASSW type{};
    type.lpfnWndProc = windowProc;
    type.hInstance = instance;
    type.lpszClassName = GuardianClass;
    RegisterClassW(&type);
    const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, GuardianClass, L"Taskbar guardian", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    // The emergency exit, in case the bar is open but not responding.
    RegisterHotKey(window, 1, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'E');

    Ending ending = Ending::Asked;
    for (Patience patience;;)
    {
        DWORD code = ERROR_FILE_NOT_FOUND;
        if (const HANDLE bar = launch(places_.bar, L"--shell"))
        {
            waitForEnd(bar);
            GetExitCodeProcess(bar, &code);
            CloseHandle(bar);
        }
        // When signing out the bar ends before the guardian, and that is not a crash. If it is cancelled, the bar has to be opened again.
        const bool sessionClosing = GetSystemMetrics(SM_SHUTTINGDOWN) != 0;
        write(L"The taskbar ended with code " + std::to_wstring(code) + (sessionClosing ? L" while signing out" : L""));
        while (GetSystemMetrics(SM_SHUTTINGDOWN))
        {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, ShutdownTick, QS_ALLINPUT);
            pump();
        }
        if (sessionClosing)
            continue;
        if (asked_ || code == 0)
            break;
        if (patience.runsOut(GetTickCount64()))
        {
            ending = Ending::Failing;
            break;
        }
    }
    DestroyWindow(window);
    return ending;
}

void Guardian::waitForEnd(HANDLE bar)
{
    while (!asked_ && MsgWaitForMultipleObjects(1, &bar, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
        pump();
    if (!asked_)
        return;
    if (const HWND control = FindWindowW(ControlClass, nullptr))
        PostMessageW(control, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(bar, CloseWait) == WAIT_TIMEOUT)
    {
        TerminateProcess(bar, 0);
        WaitForSingleObject(bar, CloseWait);
    }
}

HANDLE Guardian::launch(const std::wstring& program, const wchar_t* arguments) const
{
    std::wstring command = L"\"" + program + L"\" " + arguments;
    STARTUPINFOW startup{sizeof startup};
    startup.dwFlags = STARTF_FORCEOFFFEEDBACK;
    PROCESS_INFORMATION process;
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
    {
        write(L"Could not open " + program + L": error " + std::to_wstring(GetLastError()));
        return nullptr;
    }
    CloseHandle(process.hThread);
    return process.hProcess;
}

bool Guardian::returnToExplorer() const
{
    deactivate(); // before opening it: Explorer only creates its taskbar if it is the registered shell
    if (const HWND desktop = FindWindowW(DesktopClass, nullptr)) // if the bar crashed, its desktop is still there
        PostMessageW(desktop, WM_CLOSE, 0, 0);
    closeStoreHost();
    const ULONGLONG started = GetTickCount64();
    const HANDLE explorer = launch(places_.explorer, L"");
    if (!explorer)
        return false;
    CloseHandle(explorer);
    while (!FindWindowW(L"Shell_TrayWnd", nullptr))
    {
        if (GetTickCount64() - started > ExplorerWait)
        {
            write(L"Explorer did not create its taskbar");
            return false;
        }
        Sleep(ExplorerTick);
    }
    write(L"Explorer created its taskbar in " + std::to_wstring(GetTickCount64() - started) + L" ms");
    return true;
}

void Guardian::write(const std::wstring& line) const
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t time[32];
    swprintf_s(time, L"%04d-%02d-%02d %02d:%02d:%02d  ", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    const std::wstring text = time + line + L"\r\n";
    std::string utf8(text.size() * 3, '\0');
    utf8.resize(WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr));
    const HANDLE file = CreateFileW(places_.log.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    DWORD written;
    WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    CloseHandle(file);
}
