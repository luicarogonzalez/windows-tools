#include "app.h"
#include "mini.h"
#include "prepare.h"
#include "window.h"

#include <dbt.h>
#include <hidsdi.h>
#include <shellapi.h>

#include <algorithm>

#pragma comment(lib, "shell32.lib")

namespace
{
constexpr UINT WM_TRAY = WM_APP + 10;
constexpr UINT_PTR SaveTimer = 1, ProgramTimer = 2, ResumeTimer = 3;
constexpr int MiniHotkey = 1;
constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
enum Command : WORD { OpenWindow = 1, ToggleMini = 2, Quit = 3 };
App* theApp = nullptr; // the Windows event for window changes does not allow passing data of our own
} // namespace

App::App() { theApp = this; }
App::~App() { theApp = nullptr; }

int App::run(HINSTANCE instance, bool hidden)
{
    instance_ = instance;
    const bool firstTime = !settings.load();
    themeMenus(theme.dark);

    WNDCLASSEXW type{sizeof type};
    type.lpfnWndProc = windowProc;
    type.hInstance = instance;
    type.lpszClassName = ResidentClass;
    RegisterClassExW(&type);
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW, ResidentClass, AppName, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, this);
    if (!window_) return 1;

    DEV_BROADCAST_DEVICEINTERFACE_W filter{sizeof filter, DBT_DEVTYP_DEVICEINTERFACE};
    HidD_GetHidGuid(&filter.dbcc_classguid);
    deviceNotice_ = RegisterDeviceNotificationW(window_, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);

    addTrayIcon();
    updateHotkey();
    updateProgramWatch();
    applyPlan();
    engine.start(window_);
    if (settings.mini.visible) showMini(true);
    if (!hidden || firstTime) SendMessageW(window_, WM_COMMAND, OpenWindow, 0);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    engine.stop();
    return 0;
}

void App::applyPlan()
{
    const Profile& current = profile();
    engine.apply({current.pump, current.fan, current.light, current.screen, settings.orientation, settings.fahrenheit, settings.alerts, settings.alertAt});
}

void App::changed()
{
    applyPlan();
    updateHotkey();
    updateProgramWatch();
    if (mini_) mini_->update();
    if (main_) main_->refresh();
    SetTimer(window_, SaveTimer, 800, nullptr);
}

void App::updateWatch()
{
    MetricSet wanted = main_ ? main_->metrics() : 0;
    if (mini_ && mini_->isOpen()) wanted |= settings.mini.metrics;
    engine.watch(wanted);
}

void App::showMini(bool visible)
{
    if (!mini_) mini_ = std::make_unique<MiniWindow>(*this);
    visible ? mini_->show() : mini_->hide();
    settings.mini.visible = visible;
    changed();
    updateWatch();
}

void App::selectProfile(int index)
{
    leaveProgram();
    settings.active = index;
    changed();
    updateWatch();
}

void App::removeProfile(int index)
{
    leaveProgram();
    settings.profiles.erase(settings.profiles.begin() + index);
    if (settings.active > index || settings.active >= static_cast<int>(settings.profiles.size())) settings.active--;
    changed();
}

bool App::startsWithWindows() { return RegGetValueW(HKEY_CURRENT_USER, RunKey, AppName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }

void App::startWithWindows(bool enabled)
{
    const std::wstring command = L"\"" + programPath() + L"\" --hidden";
    if (enabled) RegSetKeyValueW(HKEY_CURRENT_USER, RunKey, AppName, REG_SZ, command.c_str(), static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    else RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey, AppName);
}

int App::menu(HWND owner, POINT at, const std::vector<std::wstring>& items, const std::function<bool(int)>& checked)
{
    const HMENU menu = CreatePopupMenu();
    for (int i = 0; i < static_cast<int>(items.size()); i++)
        AppendMenuW(menu, items[i].empty() ? MF_SEPARATOR : MF_STRING | (checked && checked(i) ? MF_CHECKED : 0u), static_cast<UINT_PTR>(i) + 1, items[i].c_str());
    SetForegroundWindow(owner); // otherwise the menu does not close when clicking outside
    const int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, at.x, at.y, 0, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(menu);
    return chosen - 1;
}

void App::addTrayIcon()
{
    NOTIFYICONDATAW icon{sizeof icon, window_, 1, NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP, WM_TRAY};
    icon.hIcon = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    wcscpy_s(icon.szTip, AppName);
    Shell_NotifyIconW(NIM_ADD, &icon);
    icon.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &icon);
}

void App::notify(const std::wstring& title, const std::wstring& text)
{
    NOTIFYICONDATAW icon{sizeof icon, window_, 1, NIF_INFO};
    icon.dwInfoFlags = NIIF_WARNING;
    wcsncpy_s(icon.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(icon.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &icon);
}

void App::trayMenu()
{
    std::vector<std::wstring> items{L"Open Flowrate", L"Mini mode", L""};
    const int firstProfile = static_cast<int>(items.size()), profiles = static_cast<int>(settings.profiles.size());
    for (const Profile& each : settings.profiles) items.push_back(L"Profile: " + each.name);
    items.push_back(L"");
    items.push_back(L"Exit");
    POINT at;
    GetCursorPos(&at);
    const int chosen = menu(window_, at, items, [&](int i) { return i == 1 ? settings.mini.visible : i - firstProfile == currentProfile(); });
    if (chosen == 0) SendMessageW(window_, WM_COMMAND, OpenWindow, 0);
    else if (chosen == 1) showMini(!settings.mini.visible);
    else if (chosen >= firstProfile && chosen < firstProfile + profiles) selectProfile(chosen - firstProfile);
    else if (chosen == static_cast<int>(items.size()) - 1) SendMessageW(window_, WM_COMMAND, Quit, 0);
}

void App::updateHotkey()
{
    if (hotkeyOn_ == settings.mini.hotkey) return;
    if (settings.mini.hotkey) RegisterHotKey(window_, MiniHotkey, MOD_CONTROL | MOD_NOREPEAT, 'M');
    else UnregisterHotKey(window_, MiniHotkey);
    hotkeyOn_ = settings.mini.hotkey;
}

// ---------------------------------------------------------------- Profiles by program

/// Windows reports when the active window changes, so there is no need to check the processes every so often. If no
/// profile has programs, the event is not even requested.
void App::updateProgramWatch()
{
    const bool needed = std::any_of(settings.profiles.begin(), settings.profiles.end(), [](const Profile& each) { return !each.programs.empty(); });
    if (needed && !foregroundHook_)
        foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                          [](HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD) { if (theApp) theApp->checkForeground(window); }, 0, 0,
                                          WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    else if (!needed && foregroundHook_)
    {
        UnhookWinEvent(foregroundHook_);
        foregroundHook_ = nullptr;
        leaveProgram();
    }
}

void App::checkForeground(HWND window)
{
    DWORD id = 0, size = MAX_PATH;
    GetWindowThreadProcessId(window, &id);
    Handle process = own(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, id));
    wchar_t path[MAX_PATH];
    if (!process || !QueryFullProcessImageNameW(process.get(), 0, path, &size)) return;
    const std::wstring name = lower(fileName(path));
    for (int i = 0; i < static_cast<int>(settings.profiles.size()); i++)
    {
        const auto& programs = settings.profiles[i].programs;
        if (std::find(programs.begin(), programs.end(), name) == programs.end()) continue;
        program_ = std::move(process);
        SetTimer(window_, ProgramTimer, 3000, nullptr); // to notice when it closes
        if (programProfile_ == i) return;
        programProfile_ = i;
        applyPlan();
        updateWatch();
        if (main_) main_->refresh();
        return;
    }
}

/// Goes back to the profile chosen by hand.
void App::leaveProgram()
{
    KillTimer(window_, ProgramTimer);
    program_.reset();
    if (programProfile_ < 0) return;
    programProfile_ = -1;
    applyPlan();
    updateWatch();
    if (main_) main_->refresh();
}

// ---------------------------------------------------------------- Messages

LRESULT CALLBACK App::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto self = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT App::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == taskbarCreated_ && taskbarCreated_) // Explorer restarted and lost the icon
    {
        addTrayIcon();
        return 0;
    }
    switch (message)
    {
    case WM_READINGS:
    {
        const Readings now = engine.readings();
        if (main_ && main_->isOpen()) main_->onReadings(now);
        if (mini_ && mini_->isOpen()) mini_->onReadings(now);
        return 0;
    }
    case WM_ALERT:
        if (static_cast<Alert>(wParam) == Alert::Hot)
            notify(L"The liquid is hot", L"It reached " + showText(Metric::LiquidTemp, static_cast<double>(lParam), settings.fahrenheit) + L". Check the pump, the fans and the radiator.");
        else notify(L"The pump seems to have stopped", L"It reports less than 100 rpm. If it does not start spinning again, turn off the computer so it does not overheat.");
        return 0;
    case WM_TRAY:
        if (LOWORD(lParam) == NIN_SELECT || LOWORD(lParam) == NIN_KEYSELECT) SendMessageW(window_, WM_COMMAND, OpenWindow, 0);
        else if (LOWORD(lParam) == WM_CONTEXTMENU) trayMenu();
        return 0;
    case WM_COMMAND:
        if (wParam == OpenWindow)
        {
            if (!main_) main_ = std::make_unique<MainWindow>(*this);
            main_->show();
        }
        else if (wParam == ToggleMini) showMini(!settings.mini.visible);
        else if (wParam == Quit) DestroyWindow(window_);
        return 0;
    case WM_HOTKEY: showMini(!settings.mini.visible); return 0;
    case WM_TIMER:
        if (wParam == SaveTimer)
        {
            KillTimer(window_, SaveTimer);
            settings.save();
        }
        else if (wParam == ProgramTimer && (!program_ || WaitForSingleObject(program_.get(), 0) == WAIT_OBJECT_0)) leaveProgram();
        else if (wParam == ResumeTimer)
        {
            KillTimer(window_, ResumeTimer);
            engine.reconnect();
        }
        return 0;
    case WM_COPYDATA:
    {
        // It only comes from our own helper: a file name within the images folder.
        const auto data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
        if (data->dwData != ChosenImage || data->cbData < sizeof(wchar_t) || data->cbData > 1024) return FALSE;
        const std::wstring name(static_cast<const wchar_t*>(data->lpData), data->cbData / sizeof(wchar_t) - 1);
        if (name.empty() || name != fileName(name)) return FALSE;
        profile().screen.image = name;
        profile().screen.mode = ScreenMode::Image;
        changed();
        return TRUE;
    }
    case WM_DEVICECHANGE:
        // When something is plugged in over USB several notices arrive: wait for them to finish.
        if (wParam == DBT_DEVICEARRIVAL && engine.krakenState() != KrakenState::Connected) SetTimer(window_, ResumeTimer, 1000, nullptr);
        return TRUE;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMRESUMEAUTOMATIC) SetTimer(window_, ResumeTimer, 3000, nullptr); // the Kraken takes a while to wake up
        return TRUE;
    case WM_SETTINGCHANGE:
        if (lParam && !wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet"))
        {
            theme = currentTheme();
            themeMenus(theme.dark);
            if (main_) main_->onThemeChanged();
            if (mini_) mini_->update();
        }
        return 0;
    case WM_ENDSESSION:
        if (wParam) settings.save();
        return 0;
    case WM_CLOSE:
        DestroyWindow(window_);
        return 0;
    case WM_DESTROY:
    {
        main_.reset();
        mini_.reset();
        settings.save();
        if (foregroundHook_) UnhookWinEvent(foregroundHook_);
        if (deviceNotice_) UnregisterDeviceNotification(deviceNotice_);
        NOTIFYICONDATAW icon{sizeof icon, window_, 1};
        Shell_NotifyIconW(NIM_DELETE, &icon);
        PostQuitMessage(0);
        return 0;
    }
    default: return DefWindowProcW(window_, message, wParam, lParam);
    }
}
