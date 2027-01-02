#include <winsock2.h> // before windows.h
#include <ws2ipdef.h>

#include "shell.h"
#include "arrange.h"
#include "shortcuts.h"
#include "helper.h"
#include "change_server.h"
#include "watchdog.h"

#include <dbt.h>
#include <dwmapi.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <iphlpapi.h>

#include <algorithm>

Shell shell;

namespace
{
constexpr wchar_t PersonalizeKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr wchar_t AccentKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent";
// "File Explorer" as a place and not as a program: plain explorer.exe, if no other Windows desktop is
// open, becomes one, with its taskbar and everything.
constexpr wchar_t FileExplorer[] = L"shell:::{52205FD8-5DFB-447D-801A-D0B52F2E83E1}";
constexpr wchar_t DesktopToolbarValue[] = L"DesktopToolbar";
constexpr wchar_t SearchMutex[] = L"Local\\QuickSearch"; // the mark that QuickSearch (..\search) is open

enum Timer : UINT_PTR { HoverTimer = 1, PopupTimer, ClockTimer, RebuildTimer, SettleTimer, StatusTimer };
constexpr UINT HoverDelay = 400, SwitchDelay = 100, PopupTick = 100, RebuildDelay = 500, SettleDelay = 200, StatusDelay = 1000, OrphanWait = 2000;
constexpr int OutsideTicksToHide = 3;

// Notifications Windows sends but does not document: a window went full screen or stopped being so.
constexpr WPARAM ShellFullscreenEnter = 53, ShellFullscreenExit = 54;

constexpr UINT SystemIconMessage = WM_APP + 1, NetworkChangedMessage = WM_APP + 3;
enum SystemIcon : UINT { UsbIcon = 1, NetworkIcon, VolumeIcon, BluetoothIcon };

enum Command : int { NewWindow = 1, Pin, CloseAll, TaskManager, ShowDesktopCommand, ToggleDesktopToolbar, Quit,
                     Files, Settings, RunDialog, Lock, SignOut, Sleep_, Restart, ShutDown,
                     VolumeMixer, SoundDevices, SoundSettings, NetworkSettings, NetworkAdapters, WirelessNetworks, BluetoothSettings, BluetoothSend };

bool coversMonitor(HWND window, HMONITOR monitor)
{
    MONITORINFO info{sizeof info};
    RECT area, shared;
    return GetMonitorInfoW(monitor, &info) && GetWindowRect(window, &area) && IntersectRect(&shared, &area, &info.rcMonitor) &&
           EqualRect(&shared, &info.rcMonitor);
}

/// Whether another program is being used over a full-screen window, such as the search that the Windows key opens over a game.
/// The program's own dialog boxes do not count, nor does what fills the monitor too: the desktop, or the shade for taking a screenshot.
bool isInUseOver(HWND active, HWND fullscreen, HMONITOR monitor)
{
    DWORD activeProcess = 0, fullscreenProcess = 0;
    GetWindowThreadProcessId(active, &activeProcess);
    GetWindowThreadProcessId(fullscreen, &fullscreenProcess);
    return IsWindowVisible(active) && activeProcess != fullscreenProcess && MonitorFromWindow(active, MONITOR_DEFAULTTONULL) == monitor &&
           !coversMonitor(active, monitor);
}

void watchNetwork(HWND notified)
{
    HANDLE registration;
    NotifyNetworkConnectivityHintChange([](void* window, NL_NETWORK_CONNECTIVITY_HINT) {
        PostMessageW(static_cast<HWND>(window), NetworkChangedMessage, 0, 0); // arrives from another thread
    }, notified, FALSE, &registration);
}

/// What Windows expects from whoever takes Explorer's place.
/// publish: also check that file change notifications are delivered by this bar.
void prepareSession(HWND control, bool publish = true)
{
    // Without these two things, every minimized window ends up as a small title bar in the corner of the screen, and nobody
    // receives the RegisterShellHookWindow messages. The second is undocumented: it is the "task window".
    MINIMIZEDMETRICS metrics{sizeof metrics};
    if (SystemParametersInfoW(SPI_GETMINIMIZEDMETRICS, sizeof metrics, &metrics, 0) && !(metrics.iArrange & ARW_HIDE))
    {
        metrics.iArrange |= ARW_HIDE;
        SystemParametersInfoW(SPI_SETMINIMIZEDMETRICS, sizeof metrics, &metrics, 0);
    }
    if (const auto setTaskWindow = reinterpret_cast<BOOL(WINAPI*)(HWND)>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetTaskmanWindow")))
    {
        // While the host for Store apps is running, the role belongs to it: if it is taken away, the apps open but their
        // windows stay hidden. The messages about windows arrive all the same.
        const HANDLE host = openStoreHost();
        if (host)
            CloseHandle(host);
        // Windows rejects it if there already is one, even if it is the same. Repeating it matters when another desktop passed through.
        if (!host)
            setTaskWindow(nullptr);
        static HWND changeServer = nullptr;
        if (!changeServer)
            changeServer = createChangeServer(control); // here, while there is no desktop window
        if (!host)
            setTaskWindow(control);
        if (publish && changeServer && !isChangeServerPublished(changeServer))
            startHelper(L"--change-server " + std::to_wstring(reinterpret_cast<UINT_PTR>(changeServer))); // when it finishes, it asks to come through here again
    }
    // When signing out, after the applications: if one of them cancels it, the bar is still there.
    constexpr DWORD AfterApplications = 0x110;
    SetProcessShutdownParameters(AfterApplications, 0);
}

/// Windows opens Explorer on its own if it thinks whoever took its place has crashed. This asks it to close as if the
/// user had chosen "Exit Explorer"; killing it would make Windows open it again.
/// Returns false if it is not there.
bool dismissExplorer()
{
    constexpr UINT ExitExplorer = WM_USER + 436; // undocumented
    const HWND bar = explorerBar();
    if (bar)
        PostMessageW(bar, ExitExplorer, 0, 0);
    return bar != nullptr;
}

/// Signals that there is something to show. Until then Windows keeps the welcome screen up.
void announceDesktop()
{
    for (const wchar_t* name : {L"ShellReadyEvent", L"ShellDesktopSwitchEvent"})
        if (const HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, name))
        {
            SetEvent(event);
            CloseHandle(event);
        }
}

/// The one used most recently: the one furthest in front.
HWND latestWindow(const App& app)
{
    for (HWND window = GetTopWindow(nullptr); window; window = GetWindow(window, GW_HWNDNEXT))
        if (std::find(app.windows.begin(), app.windows.end(), window) != app.windows.end())
            return window;
    return app.windows.front();
}

/// The Start button of the Windows taskbar on a secondary monitor, or null if there is none.
HWND secondaryStartButton(HMONITOR monitor)
{
    for (HWND bar = nullptr; (bar = FindWindowExW(nullptr, bar, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr;)
        if (MonitorFromWindow(bar, MONITOR_DEFAULTTONULL) == monitor)
            return FindWindowExW(bar, nullptr, L"Start", nullptr);
    return nullptr;
}
}

bool Shell::start(HINSTANCE instance, bool standalone)
{
    instance_ = instance;
    standalone_ = standalone;
    shellHookMessage_ = RegisterWindowMessageW(L"SHELLHOOK");
    explorerStartedMessage_ = RegisterWindowMessageW(L"TaskbarCreated");

    PWSTR name = nullptr;
    PIDLIST_ABSOLUTE desktop = nullptr;
    if (SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_Desktop, 0, nullptr, &desktop)) &&
        SUCCEEDED(SHGetNameFromIDList(desktop, SIGDN_NORMALDISPLAY, &name)))
        desktopName_ = name;
    CoTaskMemFree(name);
    CoTaskMemFree(desktop);
    desktopToolbar_ = readNumber(SettingsKey, DesktopToolbarValue, 1) != 0;

    WNDCLASSEXW type{sizeof type};
    type.lpfnWndProc = controlProc;
    type.hInstance = instance;
    type.lpszClassName = ControlClass;
    RegisterClassExW(&type);
    control_ = CreateWindowExW(WS_EX_TOOLWINDOW, ControlClass, L"Taskbar", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!control_ || !popup_.create(instance) || !hiddenIcons_.create(instance, L"Hidden icons") ||
        !volumePanel_.create(instance, L"Volume") || !calendar_.create(instance, L"Calendar") || !notices_.create(instance))
        return false;

    if (standalone_)
        prepareSession(control_);
    loadTheme();
    tasks_.load(MulDiv(24, GetDpiForSystem(), 96));
    createBars();
    if (bars_.empty() || !tray_.create(instance, MulDiv(16, GetDpiForSystem(), 96)))
        return false;
    for (const App& app : tasks_.apps())
        if (!app.windows.empty())
            requestIcon(app.windows.front());

    // From here on everything arrives as notifications: nothing is polled.
    RegisterShellHookWindow(control_);
    SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr, cloakChanged, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    // The shell messages only promise windows without an owner, and the search has one.
    SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, foregroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    scheduleClock();
    settle();
    startHelper(L"--backdrop");
    if (standalone_)
    {
        announceDesktop();
        registerShortcuts(control_);
        watchStartKey(control_);
        volume_.start(control_);
        updateSystemIcons();
        watchNetwork(control_);
        // The one left by a bar that crashed no longer gets change notifications: that bar was delivering them.
        if (const HWND orphan = FindWindowW(DesktopClass, nullptr))
            SendMessageTimeoutW(orphan, WM_CLOSE, 0, 0, SMTO_ABORTIFHUNG, OrphanWait, nullptr);
        startHelper(L"--desktop");
        startHelper(L"--status");
        SendNotifyMessageW(HWND_BROADCAST, explorerStartedMessage_, 0, 0); // programs that are already open put their icons back
        startHelper(L"--startup");
        if (const HANDLE host = openStoreHost()) // left over from before the bar restarted: someone has to turn it off
        {
            CloseHandle(host);
            startHelper(L"--store");
        }
        if (explorerBar())
            SetTimer(control_, RebuildTimer, RebuildDelay, nullptr);
    }
    return true;
}

LRESULT CALLBACK Shell::controlProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    return shell.control_ ? shell.handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Shell::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == shellHookMessage_)
    {
        if (wParam == HSHELL_GETMINRECT)
            return answerButtonArea(*reinterpret_cast<SHELLHOOKINFO*>(lParam));
        windowMessage(wParam, reinterpret_cast<HWND>(lParam));
        return 0;
    }
    if (message == backdropReadyMessage())
    {
        for (const auto& bar : bars_)
            bar->loadBackdrop();
        return 0;
    }
    if (message == takeRoleMessage())
    {
        if (standalone_)
            prepareSession(control_, !wParam); // the helper that publishes the notifications must not start itself again
        return 0;
    }
    if (message == explorerStartedMessage_)
    {
        SetTimer(control_, RebuildTimer, RebuildDelay, nullptr);
        return 0;
    }

    switch (message)
    {
    case WM_TIMER:
        switch (wParam)
        {
        case HoverTimer:
            KillTimer(control_, HoverTimer);
            if (switching_)
                switchPopup();
            else if (hoverBar_)
                showPopup(*hoverBar_, hoverSlot_);
            else if (trayTip_.icon >= 0)
                showTrayTip(trayTip_.icon, trayTip_.area, trayTip_.dpi);
            break;
        case PopupTimer:
            watchPopup();
            break;
        case ClockTimer:
            scheduleClock();
            tray_.dropDead();
            tray_.stayFirst();
            refresh();
            if (standalone_ && !FindWindowW(DesktopClass, nullptr))
                startHelper(L"--desktop"); // it crashed
            break;
        case RebuildTimer:
            if (standalone_ && dismissExplorer())
                break; // the timer keeps running: check again until it is gone
            KillTimer(control_, RebuildTimer);
            if (standalone_)
                prepareSession(control_); // while Explorer was here, the task window was its own
            tray_.dropDead();
            loadTheme();
            createBars();
            tray_.syncWithExplorer();
            settle();
            break;
        case StatusTimer:
            KillTimer(control_, StatusTimer);
            startHelper(L"--status");
            break;
        case SettleTimer:
            KillTimer(control_, SettleTimer);
            stayOnTop();
            break;
        }
        return 0;

    case WM_SETTINGCHANGE:
        if (wParam == SPI_SETDESKWALLPAPER)
            startHelper(L"--backdrop");
        else if (lParam && std::wstring(reinterpret_cast<const wchar_t*>(lParam)) == L"ImmersiveColorSet")
        {
            loadTheme();
            for (const auto& bar : bars_)
                bar->loadBackdrop();
            startHelper(L"--backdrop");
        }
        else if (lParam && std::wstring(reinterpret_cast<const wchar_t*>(lParam)) == L"intl")
            refresh();
        return 0;

    case WM_DISPLAYCHANGE:
        SetTimer(control_, RebuildTimer, RebuildDelay, nullptr);
        return 0;

    case WM_TIMECHANGE:
    case WM_POWERBROADCAST:
        scheduleClock();
        refresh();
        return TRUE;

    case volumeMessage:
        if (wParam) // the sound output changed, not just its level
        {
            volume_.reconnect();
            volumePanel_.outputsChanged();
        }
        updateVolumeIcon();
        volumePanel_.refresh();
        return 0;

    case SystemIconMessage:
        systemIconClicked(static_cast<UINT>(wParam), static_cast<UINT>(lParam));
        return 0;

    case NetworkChangedMessage:
    case WM_DEVICECHANGE:
        if (standalone_) // several usually arrive in a row: ask once, when they settle down
            SetTimer(control_, StatusTimer, StatusDelay, nullptr);
        return TRUE;

    case WM_COPYDATA:
        if (const auto& data = *reinterpret_cast<const COPYDATASTRUCT*>(lParam); data.dwData == SystemStatusData && data.cbData == sizeof status_)
        {
            status_ = *static_cast<const SystemStatus*>(data.lpData);
            status_.networkName[ARRAYSIZE(status_.networkName) - 1] = L'\0';
            updateSystemIcons();
        }
        return TRUE;

    case WM_HOTKEY:
        shortcut(static_cast<int>(wParam));
        return 0;

    case WM_CLOSE:
        DestroyWindow(control_);
        return 0;

    case WM_DESTROY:
        DeregisterShellHookWindow(control_);
        if (const HWND desktop = FindWindowW(DesktopClass, nullptr); desktop && standalone_)
            PostMessageW(desktop, WM_CLOSE, 0, 0);
        tray_.destroy();
        hiddenIcons_.hide();
        volumePanel_.hide();
        calendar_.hide();
        popup_.hide();
        bars_.clear();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(control_, message, wParam, lParam);
}

void Shell::windowMessage(WPARAM code, HWND window)
{
    switch (code)
    {
    case HSHELL_WINDOWDESTROYED:
    case HSHELL_WINDOWREPLACED:
        if (tasks_.remove(window))
            popup_.forget(window);
        break;

    case HSHELL_WINDOWCREATED:
    case HSHELL_WINDOWREPLACING:
        if (tasks_.update(window))
            requestIcon(window);
        break;

    case HSHELL_REDRAW: // its title or its icon changed
        if (tasks_.update(window) || tasks_.usesWindowIcon(window))
            requestIcon(window);
        popup_.titleChanged(window);
        break;

    case HSHELL_FLASH:
        tasks_.setFlashing(window);
        break;

    case HSHELL_WINDOWACTIVATED:
    case HSHELL_RUDEAPPACTIVATED:
    {
        if (!window)
            window = GetForegroundWindow();
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        if (process == GetCurrentProcessId())
            return; // one of the bar's menus: the active window is still the same
        if (tasks_.update(window))
            requestIcon(window);
        tasks_.setActive(window);
        popup_.refresh();
        settle();
        break;
    }

    case HSHELL_TASKMAN: // the Windows key alone
        if (standalone_)
            openSearch();
        return;

    case HSHELL_APPCOMMAND:
        if (standalone_)
            mediaKey(GET_APPCOMMAND_LPARAM(reinterpret_cast<LPARAM>(window)));
        return;

    case HSHELL_MONITORCHANGED:
    case ShellFullscreenEnter:
    case ShellFullscreenExit:
        settle();
        return;

    default:
        return;
    }
    refresh();
}

bool Shell::answerButtonArea(SHELLHOOKINFO& question) const
{
    // Without an answer Windows animates towards nowhere, and a restored window stays off the screen until something else
    // redraws it: sometimes for seconds.
    if (!standalone_ || bars_.empty())
        return false; // Explorer answers
    const HMONITOR monitor = MonitorFromWindow(question.hwnd, MONITOR_DEFAULTTOPRIMARY); // if minimized, the one it will go back to
    const auto found = std::find_if(bars_.begin(), bars_.end(), [&](const auto& bar) { return bar->monitor() == monitor; });
    const Bar& bar = found == bars_.end() ? *bars_.front() : **found;
    const App* app = tasks_.appOf(question.hwnd);
    const RECT area = bar.areaOfApp(app ? static_cast<int>(app - tasks_.apps().data()) : -1);
    // Undocumented: two 16-bit coordinates in each field, as in the days of 16-bit programs. A plain rectangle is as bad as no answer.
    question.rc.left = MAKELONG(area.left, area.top);
    question.rc.top = MAKELONG(area.right, area.bottom);
    return true;
}

void CALLBACK Shell::cloakChanged(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG, DWORD, DWORD)
{
    if (object != OBJID_WINDOW || GetAncestor(window, GA_ROOT) != window || !shell.tasks_.update(window))
        return;
    if (shell.tasks_.appOf(window))
        shell.requestIcon(window);
    else
        shell.popup_.forget(window);
    shell.refresh();
}

void CALLBACK Shell::foregroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) { shell.settle(); }

void Shell::requestIcon(HWND window)
{
    // Without waiting for the reply, so a hung program does not hold up the bar.
    if (tasks_.usesWindowIcon(window))
        SendMessageCallbackW(window, WM_GETICON, ICON_BIG, 0, iconArrived, 0);
}

void CALLBACK Shell::iconArrived(HWND window, UINT, ULONG_PTR, LRESULT icon)
{
    if (!icon)
        icon = static_cast<LRESULT>(GetClassLongPtrW(window, GCLP_HICON));
    if (shell.tasks_.offerIcon(window, reinterpret_cast<HICON>(icon)))
        shell.refresh();
}

void Shell::loadTheme()
{
    theme_.dark = readNumber(PersonalizeKey, L"SystemUsesLightTheme", 0) == 0;
    theme_.text = theme_.highlight = theme_.dark ? RGB(255, 255, 255) : RGB(0, 0, 0);
    // The palette goes from lightest to darkest, in RGBX.
    const std::vector<BYTE> palette = readBinary(AccentKey, L"AccentPalette");
    const size_t color = theme_.dark ? 4 : 16;
    if (palette.size() >= color + 4)
        theme_.accent = RGB(palette[color], palette[color + 1], palette[color + 2]);
    useDarkMenus(theme_.dark);
    updateSystemIcons();
}

void Shell::createBars()
{
    hidePopup();
    hoverBar_ = nullptr;
    bars_.clear();
    std::vector<HMONITOR> monitors;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, RECT*, LPARAM list) -> BOOL {
        reinterpret_cast<std::vector<HMONITOR>*>(list)->push_back(monitor);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&monitors));
    for (HMONITOR monitor : monitors)
        if (auto bar = std::make_unique<Bar>(); bar->create(instance_, monitor))
            bars_.push_back(std::move(bar));
    if (const Bar* bar = primaryBar())
        tray_.moveTo(bar->area());
    if (standalone_)
        reserveWorkArea();
}

Bar* Shell::primaryBar() const
{
    const auto found = std::find_if(bars_.begin(), bars_.end(), [](const auto& bar) { return bar->isPrimary(); });
    return found == bars_.end() ? nullptr : found->get();
}

void Shell::reserveWorkArea()
{
    // So that maximized windows reach down to the bar and not under it.
    for (const auto& bar : bars_)
    {
        MONITORINFO info{sizeof info};
        GetMonitorInfoW(bar->monitor(), &info);
        RECT work = info.rcMonitor;
        work.bottom = bar->area().top;
        if (!EqualRect(&work, &info.rcWork))
            SystemParametersInfoW(SPI_SETWORKAREA, 0, &work, SPIF_SENDCHANGE);
    }
}

void Shell::noticeCorner(RECT& area, int& dpi) const
{
    if (const Bar* bar = primaryBar())
    {
        const RECT place = bar->area();
        area = {place.left, 0, place.right, place.top};
        dpi = bar->dpi();
    }
}

void Shell::updateSystemIcons()
{
    if (!standalone_ || !primaryBar())
        return;
    const int size = MulDiv(16, GetDpiForSystem(), 96);
    auto set = [&](bool present, UINT id, wchar_t glyph, const std::wstring& tip) {
        if (present)
            tray_.setOwn(control_, SystemIconMessage, id, tip, imageFromGlyph(glyph, size, theme_.text));
        else
            tray_.removeOwn(control_, id);
    };
    constexpr wchar_t UsbGlyph = L'\uE88E', WiredGlyph = L'\uE839', WirelessGlyph = L'\uE701', NoInternetGlyph = L'\uF384', BluetoothGlyph = L'\uE702';
    const bool online = status_.network != Network::Offline && status_.hasInternet;
    const std::wstring name = status_.networkName;
    set(status_.hasEjectable, UsbIcon, UsbGlyph, L"Safely Remove Hardware and Eject Media");
    set(true, NetworkIcon, !online ? NoInternetGlyph : status_.network == Network::Wireless ? WirelessGlyph : WiredGlyph,
        status_.network == Network::Offline ? L"Not connected" : name + (online ? L"\nInternet access" : L"\nNo Internet access"));
    updateVolumeIcon();
    set(status_.hasBluetooth, BluetoothIcon, BluetoothGlyph, L"Bluetooth Devices");
}

void Shell::updateVolumeIcon()
{
    if (!standalone_)
        return;
    const int percent = volume_.percent();
    const bool muted = volume_.isMuted() || !volume_.isAvailable();
    const std::wstring tip = !volume_.isAvailable() ? L"No audio output device is installed"
                                                    : volume_.deviceName() + L": " + (muted ? L"muted" : std::to_wstring(percent) + L"%");
    tray_.setOwn(control_, SystemIconMessage, VolumeIcon, tip, imageFromGlyph(volumeGlyph(percent, muted), MulDiv(16, GetDpiForSystem(), 96), theme_.text));
}

void Shell::systemIconClicked(UINT id, UINT message)
{
    const Bar* bar = primaryBar();
    const std::vector<TrayIcon>& icons = tray_.icons();
    const auto icon = std::find_if(icons.begin(), icons.end(), [&](const TrayIcon& i) { return i.owner == control_ && i.id == id; });
    if (!bar || icon == icons.end() || (message != WM_LBUTTONUP && message != WM_RBUTTONUP))
        return;
    const RECT anchor = areaOfTrayIcon(static_cast<int>(icon - icons.begin()));
    const POINT above{(anchor.left + anchor.right) / 2, anchor.top};
    hidePopup();
    if (id == VolumeIcon && message == WM_LBUTTONUP)
        return volumePanel_.toggle(anchor, bar->dpi(), bar->colorAt(above.x - bar->area().left));
    if (id == UsbIcon)
        return startHelper(L"--eject " + std::to_wstring(above.x) + L" " + std::to_wstring(above.y));

    HMENU menu = CreatePopupMenu();
    if (id == VolumeIcon)
    {
        AppendMenuW(menu, MF_STRING, VolumeMixer, L"Volume mixer");
        AppendMenuW(menu, MF_STRING, SoundDevices, L"Sound devices");
        AppendMenuW(menu, MF_STRING, SoundSettings, L"Sound settings");
    }
    else if (id == NetworkIcon)
    {
        AppendMenuW(menu, MF_STRING, WirelessNetworks, L"Available networks");
        AppendMenuW(menu, MF_STRING, NetworkAdapters, L"Network connections");
        AppendMenuW(menu, MF_STRING, NetworkSettings, L"Network settings");
    }
    else
    {
        AppendMenuW(menu, MF_STRING, BluetoothSend, L"Send or receive a file");
        AppendMenuW(menu, MF_STRING, BluetoothSettings, L"Bluetooth settings");
    }
    switch (track(menu, above))
    {
    case VolumeMixer: open(L"sndvol.exe"); break;
    case SoundDevices: open(L"mmsys.cpl"); break;
    case SoundSettings: open(L"ms-settings:sound"); break;
    case WirelessNetworks: open(L"ms-availablenetworks:"); break;
    case NetworkAdapters: open(L"ncpa.cpl"); break;
    case NetworkSettings: open(L"ms-settings:network-status"); break;
    case BluetoothSend: open(L"fsquirt.exe"); break;
    case BluetoothSettings: open(L"ms-settings:bluetooth"); break;
    }
}

void Shell::wheelOverTray(int icon, int delta)
{
    if (tray_.icons()[icon].owner == control_ && tray_.icons()[icon].id == VolumeIcon)
        volume_.change(delta > 0 ? 2 : -2);
}

void Shell::mediaKey(int command)
{
    constexpr int VolumeStep = 2;
    if (command == APPCOMMAND_VOLUME_MUTE)
        volume_.setMuted(!volume_.isMuted());
    else if (command == APPCOMMAND_VOLUME_UP || command == APPCOMMAND_VOLUME_DOWN)
        volume_.change(command == APPCOMMAND_VOLUME_UP ? VolumeStep : -VolumeStep);
    else if (command == APPCOMMAND_LAUNCH_APP2)
        return open(L"calc.exe");
    else
        return;

    const Bar* bar = primaryBar();
    if (!bar || volumePanel_.isVisible())
        return;
    const RECT area = bar->area();
    const std::wstring level = volume_.isMuted() ? L"Muted" : L"Volume: " + std::to_wstring(volume_.percent()) + L"%";
    popup_.showLabel({area.right - MulDiv(220, bar->dpi(), 96), area.top, area.right, area.bottom}, bar->dpi(), level);
    constexpr int KeyLabelTicks = 15; // a second and a half
    outsideTicks_ = OutsideTicksToHide - KeyLabelTicks;
    SetTimer(control_, PopupTimer, PopupTick, nullptr);
}

void Shell::refresh()
{
    for (const auto& bar : bars_)
        bar->refresh();
}

void Shell::scheduleClock()
{
    // A single timer, right after the minute changes.
    SYSTEMTIME now;
    GetLocalTime(&now);
    SetTimer(control_, ClockTimer, 60000 - (now.wSecond * 1000 + now.wMilliseconds) + 20, nullptr);
}

void Shell::settle()
{
    // Windows notifies before it is done: a window may not have its final size yet, and when Start closes, Explorer's
    // taskbar takes a while to return to its place. So it is checked right away and again a bit later. While Start is
    // open there is nothing to do: Windows raises it to a layer other programs cannot reach.
    stayOnTop();
    SetTimer(control_, SettleTimer, SettleDelay, nullptr);
}

void Shell::stayOnTop()
{
    updateFullscreen();
    for (const auto& bar : bars_)
        bar->bringToTop();
    tray_.stayFirst();
}

void Shell::updateFullscreen()
{
    for (const auto& bar : bars_)
    {
        bool fullscreen = false;
        for (HWND window = GetTopWindow(nullptr); window; window = GetWindow(window, GW_HWNDNEXT))
        {
            if (!tasks_.appOf(window) || IsIconic(window) || MonitorFromWindow(window, MONITOR_DEFAULTTONULL) != bar->monitor())
                continue;
            fullscreen = coversMonitor(window, bar->monitor()) && !isInUseOver(GetForegroundWindow(), window, bar->monitor());
            break; // the frontmost one on that monitor decides
        }
        bar->setFullscreen(fullscreen);
        if (fullscreen) // nothing opened from the bar stays over the game without it
            for (Panel* panel : std::initializer_list<Panel*>{&hiddenIcons_, &volumePanel_, &calendar_})
                panel->hideOn(bar->monitor());
    }
}

void Shell::hoverChanged(Bar& bar, const Slot* slot)
{
    KillTimer(control_, HoverTimer);
    closeTrayTip();
    hoverBar_ = slot ? &bar : nullptr;
    switching_ = slot && popup_.showsWindows() && !popup_.isFor(bar.areaOf(*slot));
    if (!slot)
        return;
    hoverSlot_ = *slot;
    if (switching_)
    {
        // Hardly anyone goes straight up from the button: it is normal to brush the ones next to it on the way to the thumbnails.
        GetCursorPos(&switchCursor_);
        SetTimer(control_, HoverTimer, SwitchDelay, nullptr);
    }
    else if (popup_.isVisible())
        showPopup(bar, *slot); // one is already showing: moving to the next button switches immediately
    else
        SetTimer(control_, HoverTimer, HoverDelay, nullptr);
}

void Shell::showPopup(Bar& bar, const Slot& slot)
{
    const RECT anchor = bar.areaOf(slot);
    if (slot.part == Part::TrayIcon)
        return showTrayTip(slot.index, anchor, bar.dpi());
    std::wstring label;
    if (slot.part == Part::App && slot.index < static_cast<int>(tasks_.apps().size()))
    {
        const App& app = tasks_.apps()[slot.index];
        if (!app.windows.empty())
            popup_.showWindows(anchor, bar.dpi(), bar.colorAt((slot.left + slot.right) / 2), app.icon, app.windows);
        else
            label = displayName(app);
    }
    else if (slot.part == Part::Start)
        label = L"Start";
    else if (slot.part == Part::TrayOverflow)
        label = L"Show hidden icons";
    else if (slot.part == Part::ActionCenter)
        label = L"Action Center";
    else if (slot.part == Part::ShowDesktop)
        label = L"Show desktop";
    else if (slot.part == Part::Clock)
    {
        wchar_t date[128] = L"";
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, nullptr, nullptr, date, ARRAYSIZE(date), nullptr);
        label = date;
    }

    if (!label.empty())
        popup_.showLabel(anchor, bar.dpi(), label);
    else if (slot.part != Part::App)
        return hidePopup();
    outsideTicks_ = 0;
    SetTimer(control_, PopupTimer, PopupTick, nullptr); // only runs while something is showing
}

void Shell::showTrayTip(int icon, const RECT& area, int dpi)
{
    if (icon >= static_cast<int>(tray_.icons().size()))
        return;
    const TrayIcon& shown = tray_.icons()[icon];
    trayTip_.icon = icon;
    trayTip_.area = area;
    trayTip_.dpi = dpi;
    trayTip_.isOpen = true;
    trayTip_.isOwn = shown.version >= NOTIFYICON_VERSION_4 && !shown.showsTip;
    if (trayTip_.isOwn || shown.tip.empty())
        hidePopup();
    if (trayTip_.isOwn)
        tray_.sendMouse(icon, NIN_POPUPOPEN, {(area.left + area.right) / 2, area.top});
    else if (!shown.tip.empty())
    {
        popup_.showLabel(area, dpi, shown.tip);
        outsideTicks_ = 0;
        SetTimer(control_, PopupTimer, PopupTick, nullptr);
    }
}

void Shell::closeTrayTip()
{
    if (trayTip_.isOpen && trayTip_.isOwn && trayTip_.icon < static_cast<int>(tray_.icons().size()))
        tray_.sendMouse(trayTip_.icon, NIN_POPUPCLOSE, {trayTip_.area.left, trayTip_.area.top});
    trayTip_ = {};
}

void Shell::hiddenIconHovered(int icon, const RECT& area, int dpi)
{
    KillTimer(control_, HoverTimer);
    closeTrayTip();
    hoverBar_ = nullptr;
    switching_ = false;
    if (icon < 0)
        return;
    trayTip_.icon = icon;
    trayTip_.area = area;
    trayTip_.dpi = dpi;
    if (popup_.isVisible())
        showTrayTip(icon, area, dpi);
    else
        SetTimer(control_, HoverTimer, HoverDelay, nullptr);
}

void Shell::trayChanged()
{
    refresh();
    hiddenIcons_.refresh();
    if (!trayTip_.isOpen || trayTip_.isOwn || !popup_.isVisible() || popup_.showsWindows() || trayTip_.icon >= static_cast<int>(tray_.icons().size()))
        return;
    if (const std::wstring& tip = tray_.icons()[trayTip_.icon].tip; !tip.empty() && tip != popup_.label())
        popup_.showLabel(trayTip_.area, trayTip_.dpi, tip); // for example, the volume while it changes
}

RECT Shell::areaOfTrayIcon(int icon) const
{
    for (const auto& bar : bars_)
        if (const RECT area = bar->areaOfTrayIcon(icon); !IsRectEmpty(&area))
            return area;
    return {};
}

bool Shell::isOverBar(POINT point) const
{
    return std::any_of(bars_.begin(), bars_.end(), [&](const auto& bar) {
        const RECT area = bar->area();
        return PtInRect(&area, point);
    });
}

void Shell::progressChanged(HWND window, int value)
{
    tasks_.setProgress(window, value);
    refresh();
}

void Shell::progressStateChanged(HWND window, int state)
{
    tasks_.setProgressState(window, state);
    refresh();
}

void Shell::badgeChanged(HWND window, HICON icon)
{
    tasks_.setBadge(window, icon ? imageFromIcon(icon, MulDiv(16, GetDpiForSystem(), 96)) : Image{});
    refresh();
}

void Shell::buttonRequested(HWND window)
{
    if (tasks_.update(window))
        requestIcon(window);
    refresh();
}

void Shell::switchPopup()
{
    constexpr int Climb = 2; // pixels
    const POINT before = switchCursor_;
    if (GetCursorPos(&switchCursor_) && switchCursor_.y <= before.y - Climb)
    {
        SetTimer(control_, HoverTimer, SwitchDelay, nullptr); // still going up
        return;
    }
    switching_ = false;
    if (hoverBar_)
        showPopup(*hoverBar_, hoverSlot_);
}

void Shell::hidePopup()
{
    switching_ = false;
    KillTimer(control_, HoverTimer);
    KillTimer(control_, PopupTimer);
    popup_.hide();
}

void Shell::watchPopup()
{
    POINT cursor; // cannot be read while the session is locked
    outsideTicks_ = switching_ || (GetCursorPos(&cursor) && popup_.holds(cursor)) ? 0 : outsideTicks_ + 1;
    if (outsideTicks_ >= OutsideTicksToHide || !popup_.isVisible())
        hidePopup();
}

void Shell::clicked(Bar& bar, const Slot& slot, bool newWindow, bool asAdministrator)
{
    const HWND explorer = explorerBar();
    if (slot.part != Part::App)
    {
        hidePopup();
        closeTrayTip();
        settle();
    }
    switch (slot.part)
    {
    case Part::Start:
        if (const HWND button = secondaryStartButton(bar.monitor()))
        {
            // The only way to open it on that monitor: the command below always opens it on the primary one.
            PostMessageW(button, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, 1));
            PostMessageW(button, WM_LBUTTONUP, 0, MAKELPARAM(1, 1));
        }
        else if (explorer)
            PostMessageW(explorer, WM_SYSCOMMAND, SC_TASKLIST, 0);
        else
            openSearch(); // without Explorer there is no Start menu
        break;

    case Part::TrayOverflow:
        hiddenIcons_.toggle(bar.areaOf(slot), bar.dpi(), bar.colorAt((slot.left + slot.right) / 2));
        break;

    case Part::Clock:
        if (explorer)
            pressKeys({VK_LWIN, VK_MENU, 'D'});
        else
            calendar_.toggleToday(bar.areaOf(slot), bar.dpi(), bar.colorAt(slot.left));
        break;

    case Part::ActionCenter:
        pressKeys({VK_LWIN, 'A'});
        break;

    case Part::ShowDesktop:
        toggleDesktop();
        break;

    case Part::DesktopToolbar:
    {
        const RECT area = bar.areaOf(slot);
        startHelper(L"--desktop-menu " + std::to_wstring(area.right) + L" " + std::to_wstring(area.top));
        break;
    }

    case Part::App:
    {
        const App& app = tasks_.apps()[slot.index];
        if (newWindow || app.windows.empty())
        {
            hidePopup();
            open(app.launch, asAdministrator);
        }
        else if (app.windows.size() > 1)
        {
            if (!popup_.showsWindows() || !popup_.isFor(bar.areaOf(slot)))
                showPopup(bar, slot);
            else // the thumbnails are already up: the click is meant to switch windows, and each one moves on to the next
            {
                const HWND next = windowAfter(tasks_.active(), app.windows);
                activate(next ? next : latestWindow(app));
            }
        }
        // The thumbnail stays up: the mouse can move from the button to it after the click too.
        else if (const HWND window = app.windows.front(); window == tasks_.active() && !IsIconic(window))
            PostMessageW(window, WM_SYSCOMMAND, SC_MINIMIZE, 0);
        else
            activate(window);
        break;
    }

    default:
        break;
    }
}

void Shell::open(const std::wstring& target, bool asAdministrator)
{
    startHelper((asAdministrator ? L"--open-admin \"" : L"--open \"") + target + L"\"");
}

void Shell::raise(HWND window)
{
    hidePopup();
    activate(window);
}

void Shell::activate(HWND window)
{
    if (IsIconic(window))
        PostMessageW(window, WM_SYSCOMMAND, SC_RESTORE, 0);
    const HWND dialog = GetLastActivePopup(window); // if it has a dialog box open, the focus goes there
    const HWND target = IsWindowVisible(dialog) ? dialog : window;
    if (SetForegroundWindow(target))
        return;
    // Windows only allows it to the program that received the last input. An empty mouse event counts as such.
    INPUT nothing{};
    nothing.type = INPUT_MOUSE;
    SendInput(1, &nothing, sizeof nothing);
    SetForegroundWindow(target);
}

void Shell::close(HWND window) { PostMessageW(window, WM_SYSCOMMAND, SC_CLOSE, 0); }

void Shell::reorder(size_t from, size_t to)
{
    hidePopup();
    tasks_.move(from, to);
    refresh();
}

void Shell::draggedOver(const App& app)
{
    if (!app.windows.empty())
        raise(app.windows.back());
}

void Shell::showMenu(Bar& bar, const Slot* slot, POINT point)
{
    hidePopup();
    if (slot && slot->part == Part::App)
    {
        const RECT area = bar.areaOf(*slot);
        showAppMenu(slot->index, {(area.left + area.right) / 2, area.top});
    }
    else if (slot && slot->part == Part::Start && standalone_)
        showSystemMenu(point);
    else if (slot && slot->part == Part::Start)
        pressKeys({VK_LWIN, 'X'});
    else
        showBarMenu(point);
}

int Shell::track(HMENU menu, POINT point)
{
    const HWND previous = GetForegroundWindow();
    SetForegroundWindow(control_); // without this the menu does not close when clicking outside
    const int chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_CENTERALIGN, point.x, point.y, control_, nullptr);
    DestroyMenu(menu);
    if (GetForegroundWindow() == control_)
        SetForegroundWindow(previous);
    return chosen;
}

void Shell::showAppMenu(size_t index, POINT point)
{
    // While the menu is open, programs may open or close: afterwards it is looked up again by its target.
    const std::wstring target = tasks_.apps()[index].launch;
    HMENU menu = CreatePopupMenu();
    {
        const App& app = tasks_.apps()[index];
        AppendMenuW(menu, target.empty() ? MF_GRAYED : MF_STRING, NewWindow, displayName(app).c_str());
        AppendMenuW(menu, target.empty() ? MF_GRAYED : MF_STRING, Pin, app.pinned ? L"Unpin from taskbar" : L"Pin to taskbar");
        if (!app.windows.empty())
        {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, CloseAll, app.windows.size() > 1 ? L"Close all windows" : L"Close window");
        }
    }
    const int chosen = track(menu, point);
    const auto app = std::find_if(tasks_.apps().begin(), tasks_.apps().end(), [&](const App& a) { return a.launch == target; });
    if (app == tasks_.apps().end())
        return;
    if (chosen == NewWindow)
        open(target);
    else if (chosen == Pin)
        tasks_.setPinned(app - tasks_.apps().begin(), !app->pinned);
    else if (chosen == CloseAll)
        for (HWND window : app->windows)
            close(window);
    refresh();
}

void Shell::showBarMenu(POINT point)
{
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (desktopToolbar_ ? MF_CHECKED : 0), ToggleDesktopToolbar, (L"Show \"" + desktopName_ + L"\" on the taskbar").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ShowDesktopCommand, L"Show the desktop");
    AppendMenuW(menu, MF_STRING, TaskManager, L"Task Manager");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, Quit, L"Go back to the Windows taskbar");
    switch (track(menu, point))
    {
    case ToggleDesktopToolbar:
    {
        desktopToolbar_ = !desktopToolbar_;
        const DWORD value = desktopToolbar_;
        RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, DesktopToolbarValue, REG_DWORD, &value, sizeof value);
        refresh();
        break;
    }
    case ShowDesktopCommand:
        toggleDesktop();
        break;
    case TaskManager:
        open(L"taskmgr.exe");
        break;
    case Quit:
        PostMessageW(control_, WM_CLOSE, 0, 0);
        break;
    }
}

void Shell::showSystemMenu(POINT point)
{
    HMENU power = CreatePopupMenu();
    AppendMenuW(power, MF_STRING, Lock, L"Lock");
    AppendMenuW(power, MF_STRING, SignOut, L"Sign out");
    AppendMenuW(power, MF_STRING, Sleep_, L"Sleep");
    AppendMenuW(power, MF_STRING, Restart, L"Restart");
    AppendMenuW(power, MF_STRING, ShutDown, L"Shut down");
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, Files, L"File Explorer");
    AppendMenuW(menu, MF_STRING, Settings, L"Settings");
    AppendMenuW(menu, MF_STRING, TaskManager, L"Task Manager");
    AppendMenuW(menu, MF_STRING, RunDialog, L"Run…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(power), L"Shut down or sign out");
    switch (track(menu, point))
    {
    case Files: open(FileExplorer); break;
    case Settings: open(L"ms-settings:"); break;
    case TaskManager: open(L"taskmgr.exe"); break;
    case RunDialog: startHelper(L"--run"); break;
    case Lock: startHelper(L"--power lock"); break;
    case SignOut: startHelper(L"--power sign-out"); break;
    case Sleep_: startHelper(L"--power sleep"); break;
    case Restart: startHelper(L"--power restart"); break;
    case ShutDown: startHelper(L"--power shut-down"); break;
    }
}

void Shell::openSearch()
{
    if (const HANDLE running = OpenMutexW(SYNCHRONIZE, FALSE, SearchMutex))
    {
        CloseHandle(running);
        pressKeys({VK_LWIN, 'S'});
    }
    else if (const Bar* bar = primaryBar()) // without QuickSearch open, at least this menu
        showSystemMenu({bar->area().left, bar->area().top});
}

void Shell::shortcut(int id)
{
    switch (id)
    {
    case FilesShortcut: return open(FileExplorer);
    case RunShortcut: return startHelper(L"--run");
    case SettingsShortcut: return open(L"ms-settings:");
    case DesktopShortcut: return toggleDesktop();
    case MinimizeShortcut: return minimizeAll();
    case RestoreShortcut: return restoreAll();
    case ProjectShortcut: return open(L"DisplaySwitch.exe");
    case SnapLeftShortcut: return arrangeWindow(tasks_.active(), Direction::Left);
    case SnapRightShortcut: return arrangeWindow(tasks_.active(), Direction::Right);
    case SnapUpShortcut: return arrangeWindow(tasks_.active(), Direction::Up);
    case SnapDownShortcut: return arrangeWindow(tasks_.active(), Direction::Down);
    case MoveLeftShortcut: return moveToMonitor(tasks_.active(), -1);
    case MoveRightShortcut: return moveToMonitor(tasks_.active(), 1);
    case SystemMenuShortcut:
        if (const Bar* bar = primaryBar())
            showSystemMenu({bar->area().left, bar->area().top});
        return;
    }

    const size_t index = id - FirstAppShortcut;
    if (index >= tasks_.apps().size())
        return;
    const App& app = tasks_.apps()[index];
    if (app.windows.empty())
        return open(app.launch);
    // With several windows, each press moves on to the next.
    const HWND next = windowAfter(tasks_.active(), app.windows);
    if (next && app.windows.size() == 1)
        PostMessageW(next, WM_SYSCOMMAND, SC_MINIMIZE, 0);
    else
        raise(next ? next : app.windows.front());
}

void Shell::toggleDesktop()
{
    if (!standalone_)
        return pressKeys({VK_LWIN, 'D'});
    const auto& apps = tasks_.apps();
    const bool anyOpen = std::any_of(apps.begin(), apps.end(), [](const App& app) {
        return std::any_of(app.windows.begin(), app.windows.end(), [](HWND window) { return !IsIconic(window); });
    });
    if (anyOpen)
        minimizeAll();
    else
        restoreAll();
}

void Shell::minimizeAll()
{
    minimized_.clear();
    for (HWND window = GetTopWindow(nullptr); window; window = GetWindow(window, GW_HWNDNEXT))
        if (tasks_.appOf(window) && !IsIconic(window))
            minimized_.push_back(window);
    for (HWND window : minimized_)
        ShowWindowAsync(window, SW_SHOWMINNOACTIVE);
}

void Shell::restoreAll()
{
    for (auto window = minimized_.rbegin(); window != minimized_.rend(); ++window) // the front one last, so it ends up on top
        if (IsIconic(*window))
            ShowWindowAsync(*window, SW_RESTORE);
    minimized_.clear();
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int)
{
    if (FAILED(OleInitialize(nullptr)))
        return 1;
    if (std::wstring(arguments) == L"--exit")
    {
        if (HWND running = FindWindowW(ControlClass, nullptr))
            PostMessageW(running, WM_CLOSE, 0, 0);
        return 0;
    }
    useDarkMenus(readNumber(PersonalizeKey, L"SystemUsesLightTheme", 0) == 0);
    if (runHelper())
        return 0;

    // Only one per desktop. Windows releases the mark when the process ends.
    CreateMutexW(nullptr, FALSE, (L"Local\\Taskbar-" + desktopName()).c_str());
    // To the guardian, ending with 0 means it was closed on purpose; any other code is a failure.
    if (GetLastError() == ERROR_ALREADY_EXISTS || !shell.start(instance, std::wstring(arguments) == L"--shell"))
        return 1;
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
