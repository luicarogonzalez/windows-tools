#include "change_server.h"

#include <shlobj.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace
{
constexpr DWORD PublishWait = 3'000, PublishTick = 20;

/// Undocumented Windows functions.
template <class Function> Function undocumented(const char* name)
{
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(L"user32.dll"), name));
}

HWND publishedServer()
{
    const auto get = undocumented<HWND(WINAPI*)()>("GetShellChangeNotifyWindow");
    return get ? get() : nullptr;
}
}

HWND createChangeServer(HWND owner)
{
    // There is no way to ask for it: Windows creates it the first time a program signs up for notifications. Which ones are
    // requested here does not matter, and they are cancelled right away; the server stays.
    PIDLIST_ABSOLUTE desktop = nullptr;
    if (FAILED(SHGetKnownFolderIDList(FOLDERID_Desktop, 0, nullptr, &desktop)))
        return nullptr;
    const SHChangeNotifyEntry entry{desktop, FALSE};
    const ULONG registration = SHChangeNotifyRegister(owner, SHCNRF_ShellLevel, SHCNE_NETSHARE, WM_NULL, 1, &entry);
    CoTaskMemFree(desktop);
    if (!registration)
        return nullptr;
    SHChangeNotifyDeregister(registration);

    for (HWND window = nullptr; (window = FindWindowExW(nullptr, window, L"WorkerW", nullptr)) != nullptr;)
    {
        DWORD process = 0;
        const DWORD thread = GetWindowThreadProcessId(window, &process);
        if (process == GetCurrentProcessId() && thread != GetCurrentThreadId())
            return window;
    }
    return nullptr;
}

bool isChangeServerPublished(HWND server) { return server && publishedServer() == server; }

void publishChangeServer(HWND server)
{
    // Windows only accepts it if someone holds the desktop role through SetShellWindow, which is not the one the bar takes
    // with SetTaskmanWindow. Holding it for an instant is enough; if the Store host already has it, that works too.
    const HWND desktop = CreateWindowExW(WS_EX_TOOLWINDOW, L"Static", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr);
    if (const auto setShellWindow = undocumented<BOOL(WINAPI*)(HWND)>("SetShellWindow"))
        setShellWindow(desktop);
    if (const auto setServer = undocumented<BOOL(WINAPI*)(HWND)>("SetShellChangeNotifyWindow"))
        setServer(server);
    DestroyWindow(desktop);

    if (const HWND bar = FindWindowW(ControlClass, nullptr))
        PostMessageW(bar, takeRoleMessage(), TRUE, 0);

    // This is why it runs in a separate process: when whoever called SetShellWindow ends, Windows thinks the desktop
    // crashed and opens Explorer, unless it ends with this code.
    constexpr UINT DesktopClosedOnPurpose = 1;
    ExitProcess(DesktopClosedOnPurpose);
}

void waitForChangeServer()
{
    if (!FindWindowW(ControlClass, nullptr))
        return;
    for (const ULONGLONG start = GetTickCount64(); GetTickCount64() - start < PublishWait; Sleep(PublishTick))
        if (IsWindow(publishedServer()) && windowClass(GetShellWindow()) == ControlClass)
            return;
}
