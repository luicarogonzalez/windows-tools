#include "store.h"
#include "identity.h"
#include "watchdog.h"

#include <appmodel.h>
#include <appxpackaging.h>
#include <psapi.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::ComPtr;

namespace
{
constexpr wchar_t KeeperClass[] = L"TaskbarStore";
constexpr UINT KeepMessage = WM_APP + 1; // replies whether apps can be opened yet, and postpones the shutdown
constexpr UINT_PTR EndTimer = 1, TrimTimer = 2;
constexpr UINT FirstDelay = 15'000, EndDelay = 4'000, TrimDelay = 8'000;
constexpr DWORD ReadyWait = 10'000, ReadyTick = 50, AskAgain = 1'000, OpenWait = 4'000, OpenTick = 100;
// Undocumented. While starting, the host first publishes this object and later creates this window, which belongs to the
// manager of the apps' windows.
constexpr CLSID ImmersiveShell = {0xc2f03a33, 0x21f5, 0x47fa, {0xb4, 0xbb, 0x15, 0x63, 0x62, 0xa2, 0xf2, 0x39}};
constexpr wchar_t WindowManagerClass[] = L"WindowManagementEvents";
constexpr DWORD ManagerWait = 2'000, ManagerTick = 10;

bool hasStoreWindows()
{
    bool found = false;
    EnumWindows([](HWND window, LPARAM result) -> BOOL {
        // Windows keeps empty frames for reuse: those have no title.
        if (IsWindowVisible(window) && GetWindowTextLengthW(window) > 0 && windowClass(window) == L"ApplicationFrameWindow")
            *reinterpret_cast<bool*>(result) = true;
        return !*reinterpret_cast<bool*>(result);
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

/// When it starts, the host takes over from the bar both the desktop role and the delivery of file change notifications.
/// The bar gets the notifications back right away, and the role when the host stops.
void tellBar()
{
    if (const HWND bar = FindWindowW(ControlClass, nullptr))
        PostMessageW(bar, takeRoleMessage(), 0, 0);
}

/// The Windows key on its own is a command that Windows only gives to whoever has the desktop role. While that is the
/// host, it is recognized here and passed on to the bar. It only looks for that key, and only while one of these apps is open.
LRESULT CALLBACK keyboardProc(int code, WPARAM message, LPARAM data)
{
    static StartKey startKey;
    static const UINT shellHook = RegisterWindowMessageW(L"SHELLHOOK");
    const auto& key = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
    if (code == HC_ACTION && !(key.flags & LLKHF_INJECTED))
    {
        const StartKey::Event event = startKey.next(key.vkCode, message == WM_KEYDOWN || message == WM_SYSKEYDOWN);
        if (event == StartKey::Event::Pressed)
        {
            // A key that does not exist, so that Windows does not count it as pressed alone and the host does not open its Start menu.
            constexpr WORD Unassigned = 0xE8;
            INPUT mask[2]{};
            mask[0].type = mask[1].type = INPUT_KEYBOARD;
            mask[0].ki.wVk = mask[1].ki.wVk = Unassigned;
            mask[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(ARRAYSIZE(mask), mask, sizeof *mask);
        }
        else if (event == StartKey::Event::Tapped)
            if (const HWND bar = FindWindowW(ControlClass, nullptr))
                PostMessageW(bar, shellHook, HSHELL_TASKMAN, 0);
    }
    return CallNextHookEx(nullptr, code, message, data);
}

/// Waits until the host can show windows. An app opened before that fails or closes right away.
void waitForWindowManager(HANDLE host)
{
    const DWORD wanted = GetProcessId(host);
    for (const ULONGLONG start = GetTickCount64(); GetTickCount64() - start < ManagerWait; Sleep(ManagerTick))
        for (HWND manager = nullptr; (manager = FindWindowExW(HWND_MESSAGE, manager, WindowManagerClass, nullptr)) != nullptr;)
        {
            DWORD process = 0;
            GetWindowThreadProcessId(manager, &process);
            // It answers once its thread has finished setting up the rest.
            if (process == wanted && SendMessageTimeoutW(manager, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, ManagerWait, nullptr))
                return;
        }
}

class Keeper
{
public:
    void run();

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void waitUntilReady();

    HWND window_ = nullptr;
    HANDLE host_ = nullptr;
    UINT shellHookMessage_ = 0;
    bool ready_ = false, done_ = false;
};

LRESULT CALLBACK Keeper::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* keeper = reinterpret_cast<Keeper*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return keeper ? keeper->handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Keeper::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == KeepMessage)
    {
        SetTimer(window_, EndTimer, FirstDelay, nullptr);
        return ready_;
    }
    if (message == shellHookMessage_ && wParam == HSHELL_WINDOWDESTROYED && !hasStoreWindows())
        SetTimer(window_, EndTimer, EndDelay, nullptr); // a moment, in case it is only a change of window
    else if (message == WM_TIMER && wParam == EndTimer)
    {
        KillTimer(window_, EndTimer);
        done_ = !hasStoreWindows();
    }
    else if (message == WM_TIMER && wParam == TrimTimer)
    {
        KillTimer(window_, TrimTimer);
        EmptyWorkingSet(host_); // it never uses most of what it loaded at startup again
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

void Keeper::waitUntilReady()
{
    // The object lives on the thread that sets up the host, so it does not answer until that thread is done.
    for (const ULONGLONG start = GetTickCount64(); GetTickCount64() - start < ReadyWait; Sleep(ReadyTick))
    {
        ComPtr<IUnknown> shell;
        if (SUCCEEDED(CoCreateInstance(ImmersiveShell, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&shell))))
        {
            waitForWindowManager(host_);
            ready_ = true;
            return;
        }
        if (WaitForSingleObject(host_, 0) == WAIT_OBJECT_0)
            return;
    }
}

void Keeper::run()
{
    CreateMutexW(nullptr, FALSE, L"Local\\TaskbarStore");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
        return;
    host_ = openStoreHost(); // if it was left running from before, carry on with that one
    if (!host_)
    {
        wchar_t system[MAX_PATH];
        GetSystemDirectoryW(system, MAX_PATH);
        std::wstring program = std::wstring(system) + L"\\" + StoreHost;
        STARTUPINFOW startup{sizeof startup};
        startup.dwFlags = STARTF_FORCEOFFFEEDBACK;
        PROCESS_INFORMATION process;
        if (!CreateProcessW(program.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
            return;
        CloseHandle(process.hThread);
        host_ = process.hProcess;
    }

    WNDCLASSW type{};
    type.lpfnWndProc = windowProc;
    type.lpszClassName = KeeperClass;
    RegisterClassW(&type);
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW, KeeperClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr);
    SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    waitUntilReady();
    tellBar();
    shellHookMessage_ = RegisterWindowMessageW(L"SHELLHOOK");
    RegisterShellHookWindow(window_);
    SetTimer(window_, EndTimer, FirstDelay, nullptr);
    SetTimer(window_, TrimTimer, TrimDelay, nullptr);
    const HHOOK keyboard = ready_ ? SetWindowsHookExW(WH_KEYBOARD_LL, keyboardProc, GetModuleHandleW(nullptr), 0) : nullptr;

    while (ready_ && !done_ && MsgWaitForMultipleObjects(1, &host_, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
        for (MSG message; PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE);)
            DispatchMessageW(&message);
    ready_ = false;
    if (keyboard)
        UnhookWindowsHookEx(keyboard);
    DestroyWindow(window_);
    closeStoreHost();
    CloseHandle(host_);
    tellBar();
}

bool activate(const std::wstring& id)
{
    ComPtr<IApplicationActivationManager> manager;
    if (FAILED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&manager))))
        return false;
    CoAllowSetForegroundWindow(manager.Get(), nullptr);
    DWORD process = 0;
    return SUCCEEDED(manager->ActivateApplication(id.c_str(), nullptr, AO_NOERRORUI, &process));
}
}

StartKey::Event StartKey::next(DWORD key, bool isDown)
{
    if (key != VK_LWIN && key != VK_RWIN)
    {
        alone_ = false;
        return Event::None;
    }
    if (isDown)
    {
        if (held_) // it repeats while held down
            return Event::None;
        held_ = alone_ = true;
        return Event::Pressed;
    }
    const bool tapped = held_ && alone_;
    held_ = alone_ = false;
    return tapped ? Event::Tapped : Event::None;
}

bool opensStoreApp(const std::wstring& target)
{
    if (target.starts_with(AppsFolder))
        return target.find(L'!') != std::wstring::npos;
    // More than one letter before the colon is a URI; a single one is a drive.
    const size_t colon = target.find(L':');
    const bool isAddress = colon != std::wstring::npos && colon > 1 && target.find(L'\\') > colon;
    const std::wstring association = isAddress ? target.substr(0, colon) : PathFindExtensionW(target.c_str());
    wchar_t id[256] = L"";
    DWORD length = ARRAYSIZE(id);
    return !association.empty() &&
           SUCCEEDED(AssocQueryStringW(isAddress ? ASSOCF_IS_PROTOCOL : ASSOCF_NONE, ASSOCSTR_APPID, association.c_str(), nullptr, id, &length)) &&
           wcschr(id, L'!');
}

bool needsStoreHost(const std::wstring& id)
{
    // Its package manifest says so. If it cannot be read, assume it does: starting the host needlessly does no harm.
    const std::wstring family = id.substr(0, id.find(L'!'));
    UINT32 count = 1, length = PACKAGE_FULL_NAME_MAX_LENGTH + 1, pathLength = MAX_PATH;
    PWSTR package = nullptr;
    wchar_t name[PACKAGE_FULL_NAME_MAX_LENGTH + 1], path[MAX_PATH];
    if (GetPackagesByPackageFamily(family.c_str(), &count, &package, &length, name) != ERROR_SUCCESS || !count ||
        GetPackagePathByFullName(package, &pathLength, path) != ERROR_SUCCESS)
        return true;

    ComPtr<IStream> file;
    ComPtr<IAppxFactory> factory;
    ComPtr<IAppxManifestReader> manifest;
    ComPtr<IAppxManifestApplicationsEnumerator> applications;
    if (FAILED(SHCreateStreamOnFileEx((std::wstring(path) + L"\\AppxManifest.xml").c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, 0, FALSE, nullptr, &file)) ||
        FAILED(CoCreateInstance(CLSID_AppxFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateManifestReader(file.Get(), &manifest)) || FAILED(manifest->GetApplications(&applications)))
        return true;
    for (BOOL more = SUCCEEDED(applications->GetHasCurrent(&more)) && more; more; more = SUCCEEDED(applications->MoveNext(&more)) && more)
    {
        ComPtr<IAppxManifestApplication> application;
        PWSTR found = nullptr, entry = nullptr;
        if (FAILED(applications->GetCurrent(&application)) || FAILED(application->GetAppUserModelId(&found)))
            continue;
        const bool isIt = sameText(found, id);
        CoTaskMemFree(found);
        if (!isIt)
            continue;
        application->GetStringValue(L"EntryPoint", &entry);
        const bool isOrdinary = !entry || sameText(entry, L"Windows.FullTrustApplication");
        CoTaskMemFree(entry);
        return !isOrdinary;
    }
    return true;
}

void prepareStoreApps()
{
    if (explorerBar() || !FindWindowW(ControlClass, nullptr))
        return; // Explorer already takes care of it
    ULONGLONG asked = 0;
    for (const ULONGLONG start = GetTickCount64(); GetTickCount64() - start < ReadyWait; Sleep(ReadyTick))
    {
        const HWND keeper = FindWindowW(KeeperClass, nullptr);
        DWORD_PTR ready = FALSE;
        if (keeper && SendMessageTimeoutW(keeper, KeepMessage, 0, 0, SMTO_ABORTIFHUNG, ReadyWait, &ready) && ready)
            return;
        if (!keeper && GetTickCount64() - asked > AskAgain)
        {
            startHelper(L"--store"); // if another one is starting or ending, this one does nothing
            asked = GetTickCount64();
        }
    }
}

bool openStoreApp(const std::wstring& id)
{
    // The host goes before the first attempt. One without it fails, but Windows sometimes repeats it on its own: the app gets
    // two orders to open, closes and never shows its window.
    if (needsStoreHost(id))
        prepareStoreApps();
    for (const ULONGLONG start = GetTickCount64(); GetTickCount64() - start < OpenWait; Sleep(OpenTick))
        if (activate(id))
            return true;
    return false;
}

void hostStoreApps() { Keeper().run(); }
