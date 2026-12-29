#include "shell.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shlwapi.h>

#include <algorithm>
#include <cwchar>

namespace
{
constexpr wchar_t TrayClass[] = L"Shell_TrayWnd", TaskbandClass[] = L"TaskbarButtons", TaskbandProperty[] = L"TaskbandHWND";
constexpr wchar_t PromotedValue[] = L"VisibleIcons";
constexpr DWORD NotifySignature = 0x34753423;
constexpr UINT ForwardTimeout = 2000;

enum DataKind : ULONG_PTR { AppBarData = 0, NotifyIconData = 1, NotifyIconArea = 3 };

// What ITaskbarList sends to the taskbar. It is undocumented; it was worked out by watching the messages.
enum TaskbandMessage : UINT { ProgressValue = WM_USER + 64, ProgressState = WM_USER + 65, OverlayIcon = WM_USER + 79 };

const UINT ShellHookMessage = RegisterWindowMessageW(L"SHELLHOOK");

LRESULT forward(HWND target, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (!target)
        return 0;
    if (!InSendMessage())
        return PostMessageW(target, message, wParam, lParam);
    DWORD_PTR result = 0;
    SendMessageTimeoutW(target, message, wParam, lParam, SMTO_ABORTIFHUNG, ForwardTimeout, &result);
    return static_cast<LRESULT>(result);
}

std::wstring processPath(HWND window)
{
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    wchar_t path[1024] = L"";
    DWORD length = ARRAYSIZE(path);
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId))
    {
        QueryFullProcessImageNameW(process, 0, path, &length);
        CloseHandle(process);
    }
    return path;
}

template <size_t Size>
std::wstring bounded(const wchar_t (&text)[Size]) { return std::wstring(text, wcsnlen(text, Size)); }
}

// Window and icon handles travel as 32 bits, even from 64-bit programs.
#pragma pack(push, 4)
struct Tray::NotifyData
{
    DWORD size, owner, id, flags, callback, icon;
    wchar_t tip[128];
    DWORD state, stateMask;
    wchar_t info[256];
    DWORD version;
    wchar_t infoTitle[64];
    DWORD infoFlags;
    GUID guid;
    DWORD balloonIcon;
};

struct Tray::NotifyMessage
{
    DWORD signature, action;
    NotifyData data;
};

struct Tray::AppBarRequest
{
    DWORD size, window, callback, edge;
    RECT area;
    DWORD parameter[2];
    DWORD action, padding;
    ULONGLONG shared; // shared memory where the reply goes: a copy of the fields above
    DWORD process, morePadding;
};

struct Tray::AreaRequest
{
    DWORD signature, wants, size, padding, owner, id;
    GUID guid;
};
#pragma pack(pop)

bool Tray::create(HINSTANCE instance, int iconSize)
{
    static_assert(sizeof(NotifyData) == 956 && sizeof(AreaRequest) == 40 && sizeof(AppBarRequest) == 64, "must match what Windows sends");
    iconSize_ = iconSize;
    loadPromoted();

    WNDCLASSW type{};
    type.hInstance = instance;
    type.lpfnWndProc = taskbandProc;
    type.lpszClassName = TaskbandClass;
    RegisterClassW(&type);
    type.lpfnWndProc = trayProc;
    type.lpszClassName = TrayClass;
    RegisterClassW(&type);
    taskband_ = CreateWindowExW(0, TaskbandClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, TrayClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                              instance, nullptr);
    if (!window_ || !taskband_)
        return false;
    SetPropW(window_, TaskbandProperty, taskband_); // this is how ITaskbarList finds it
    syncWithExplorer();
    return true;
}

void Tray::destroy()
{
    if (window_)
    {
        RemovePropW(window_, TaskbandProperty);
        DestroyWindow(window_);
    }
    if (taskband_)
        DestroyWindow(taskband_);
    window_ = taskband_ = nullptr;
}

void Tray::loadPromoted()
{
    const auto saved = readList(SettingsKey, PromotedValue);
    promotedSaved_ = saved.has_value();
    promoted_ = saved.value_or(std::vector<std::wstring>{});
}

std::vector<int> Tray::shown(bool promoted) const
{
    std::vector<int> result;
    for (int i = 0; i < static_cast<int>(icons_.size()); i++)
        if (!icons_[i].hidden && icons_[i].promoted == promoted)
            result.push_back(i);
    return result;
}

void Tray::stayFirst()
{
    if (!window_ || FindWindowW(TrayClass, nullptr) == window_)
        return;
    SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    syncWithExplorer(); // there may have been changes while it was not first
}

void Tray::moveTo(const RECT& bar)
{
    SetWindowPos(window_, HWND_TOPMOST, bar.left, bar.top, bar.right - bar.left, bar.bottom - bar.top, SWP_NOACTIVATE);
}

LRESULT CALLBACK Tray::trayProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_COPYDATA && lParam)
        return shell.tray().handleData(window, wParam, *reinterpret_cast<const COPYDATASTRUCT*>(lParam));
    // What other programs ask of the Windows taskbar. Registered messages (from 0xC000) are not forwarded:
    // they are usually sent to every window, so Explorer already got them.
    if (message == WM_COMMAND || message == WM_SYSCOMMAND || (message >= WM_USER && message < 0xC000))
        return forward(explorerBar(), message, wParam, lParam);
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK Tray::taskbandProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message < WM_USER)
        return DefWindowProcW(window, message, wParam, lParam);

    LRESULT result = 0;
    if (const HWND explorer = explorerBar())
        result = forward(static_cast<HWND>(GetPropW(explorer, TaskbandProperty)), message, wParam, lParam);
    const HWND target = reinterpret_cast<HWND>(wParam);
    if (message == ProgressValue)
        shell.progressChanged(target, static_cast<int>(lParam));
    else if (message == ProgressState)
        shell.progressStateChanged(target, static_cast<int>(lParam));
    else if (message == OverlayIcon)
        shell.badgeChanged(target, reinterpret_cast<HICON>(lParam));
    else if (message == ShellHookMessage) // a program asked to add or remove its button
        shell.buttonRequested(reinterpret_cast<HWND>(lParam));
    return result;
}

LRESULT Tray::handleData(HWND, WPARAM wParam, const COPYDATASTRUCT& data)
{
    if (data.dwData == NotifyIconArea && data.cbData >= sizeof(AreaRequest))
        if (const LRESULT reply = areaReply(*static_cast<const AreaRequest*>(data.lpData)))
            return reply;

    const HWND explorer = explorerBar();
    if (data.dwData == AppBarData && !explorer)
        return data.cbData >= sizeof(AppBarRequest) ? appBarReply(*static_cast<const AppBarRequest*>(data.lpData)) : 0;
    const LRESULT result = forward(explorer, WM_COPYDATA, wParam, reinterpret_cast<LPARAM>(&data));
    if (data.dwData != NotifyIconData || data.cbData < sizeof(NotifyMessage))
        return result;
    const NotifyMessage& message = *static_cast<const NotifyMessage*>(data.lpData);
    if (message.signature != NotifySignature)
        return result;
    const bool exists = find(reinterpret_cast<HWND>(static_cast<LONG_PTR>(static_cast<LONG>(message.data.owner))), message.data.id,
                             message.data.flags & NIF_GUID ? message.data.guid : GUID{}) >= 0;
    const bool accepted = explorer ? result != 0 : (message.action == NIM_ADD) != exists;
    return apply(message, accepted);
}

bool Tray::apply(const NotifyMessage& message, bool accepted)
{
    if (!accepted)
        return false;
    const NotifyData& data = message.data;
    const HWND owner = reinterpret_cast<HWND>(static_cast<LONG_PTR>(static_cast<LONG>(data.owner)));
    const GUID guid = data.flags & NIF_GUID ? data.guid : GUID{};
    int index = find(owner, data.id, guid);

    if (message.action == NIM_DELETE)
    {
        if (index >= 0)
        {
            shell.notices().withdraw(icons_[index].owner, icons_[index].id);
            icons_.erase(icons_.begin() + index);
            shell.trayChanged();
        }
        return true;
    }
    if (message.action == NIM_SETVERSION)
    {
        if (index >= 0)
            icons_[index].version = data.version;
        return true;
    }
    if (message.action != NIM_ADD && message.action != NIM_MODIFY)
        return true;

    if (index < 0)
    {
        TrayIcon added;
        added.owner = owner;
        added.id = data.id;
        added.guid = guid;
        added.path = processPath(owner);
        added.promoted = std::find(promoted_.begin(), promoted_.end(), added.key()) != promoted_.end();
        icons_.push_back(std::move(added));
        index = static_cast<int>(icons_.size()) - 1;
    }
    TrayIcon& icon = icons_[index];
    if (owner)
        icon.owner = owner; // with a GUID it can register again from another window
    if (data.flags & NIF_MESSAGE)
        icon.callback = data.callback;
    if (data.flags & NIF_STATE && data.stateMask & NIS_HIDDEN)
        icon.hidden = data.state & NIS_HIDDEN;
    if (data.flags & NIF_TIP)
    {
        icon.tip = bounded(data.tip);
        icon.showsTip = icon.version < NOTIFYICON_VERSION_4 || data.flags & NIF_SHOWTIP;
    }
    if (data.flags & NIF_INFO && shell.isStandalone())
        showNotice(icon, data);
    if (data.flags & NIF_ICON)
        setIcon(icon, imageFromIcon(reinterpret_cast<HICON>(static_cast<LONG_PTR>(static_cast<LONG>(data.icon))), iconSize_));
    shell.trayChanged();
    return true;
}

void Tray::showNotice(const TrayIcon& icon, const NotifyData& data) const
{
    Notice notice{icon.owner, icon.id, bounded(data.infoTitle), bounded(data.info), L"", {}};
    if (notice.text.empty())
        return shell.notices().withdraw(icon.owner, icon.id);

    // The information, warning and error images are in user32.dll, in this order.
    enum { WarningIcon = 1, ErrorIcon = 3, InformationIcon = 4 };
    constexpr int ImageSize = 48;
    const DWORD kind = data.infoFlags & NIIF_ICON_MASK;
    if (kind == NIIF_USER)
        notice.image = imageFromIcon(reinterpret_cast<HICON>(static_cast<LONG_PTR>(static_cast<LONG>(data.balloonIcon ? data.balloonIcon : data.icon))));
    else if (kind != NIIF_NONE)
        notice.image = imageFromFile(L"user32.dll", kind == NIIF_WARNING ? WarningIcon : kind == NIIF_ERROR ? ErrorIcon : InformationIcon, ImageSize);
    if (notice.image.empty())
        notice.image = imageFromFile(icon.path, 0, ImageSize);
    App source;
    source.identity.path = icon.path;
    notice.source = displayName(source);
    shell.notices().show(std::move(notice));
}

LRESULT Tray::appBarReply(const AppBarRequest& request) const
{
    if (request.action == ABM_GETSTATE)
        return ABS_ALWAYSONTOP;
    if (request.action != ABM_GETTASKBARPOS)
        return request.action == ABM_NEW || request.action == ABM_QUERYPOS || request.action == ABM_SETPOS;
    void* shared = SHLockShared(reinterpret_cast<HANDLE>(request.shared), request.process);
    if (!shared)
        return FALSE;
    AppBarRequest& answer = *static_cast<AppBarRequest*>(shared); // only goes up to parameter
    GetWindowRect(window_, &answer.area);
    answer.edge = ABE_BOTTOM;
    SHUnlockShared(shared);
    return TRUE;
}

LRESULT Tray::areaReply(const AreaRequest& request) const
{
    const int index = find(reinterpret_cast<HWND>(static_cast<LONG_PTR>(static_cast<LONG>(request.owner))), request.id, request.guid);
    if (index < 0)
        return 0;
    enum { Corner = 1, Size = 2 };
    const RECT area = shell.areaOfTrayIcon(index);
    return request.wants == Corner ? MAKELONG(area.left, area.top)
           : request.wants == Size ? MAKELONG(area.right - area.left, area.bottom - area.top)
                                   : 0;
}

int Tray::find(HWND owner, UINT id, const GUID& guid) const
{
    for (int i = 0; i < static_cast<int>(icons_.size()); i++)
    {
        const TrayIcon& icon = icons_[i];
        const bool byGuid = guid != GUID{} && icon.guid != GUID{};
        if (byGuid ? icon.guid == guid : icon.owner == owner && icon.id == id)
            return i;
    }
    return -1;
}

void Tray::setIcon(TrayIcon& icon, Image image)
{
    if (image.pixels == icon.icon.pixels)
        return; // many programs send the same image over and over
    icon.icon = std::move(image);
    icon.iconVersion = ++nextIconVersion_;
}

void Tray::syncWithExplorer()
{
    const HWND explorer = explorerBar();
    if (!explorer)
        return;

    // Explorer keeps them in two toolbars: the visible one and the overflow one. Each button points, in
    // Explorer's memory, to a structure that starts like this:
    struct ExplorerIcon
    {
        HWND owner;
        UINT id, callback, state, version;
        HICON icon;
        BYTE unused[16];
        wchar_t path[260], tip[260];
    };
    static_assert(offsetof(ExplorerIcon, path) == 48 && offsetof(ExplorerIcon, tip) == 568);

    const HWND notify = FindWindowExW(explorer, nullptr, L"TrayNotifyWnd", nullptr);
    const HWND pager = notify ? FindWindowExW(notify, nullptr, L"SysPager", nullptr) : nullptr;
    const HWND overflow = FindWindowW(L"NotifyIconOverflowWindow", nullptr);
    const HWND toolbars[] = {pager ? FindWindowExW(pager, nullptr, TOOLBARCLASSNAMEW, nullptr) : nullptr,
                             overflow ? FindWindowExW(overflow, nullptr, TOOLBARCLASSNAMEW, nullptr) : nullptr};

    DWORD processId = 0;
    GetWindowThreadProcessId(explorer, &processId);
    HANDLE process = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    void* buffer = process ? VirtualAllocEx(process, nullptr, sizeof(TBBUTTON), MEM_COMMIT, PAGE_READWRITE) : nullptr;

    std::vector<TrayIcon> found;
    for (int bar = 0; buffer && bar < 2; bar++)
    {
        DWORD_PTR count = 0;
        if (toolbars[bar])
            SendMessageTimeoutW(toolbars[bar], TB_BUTTONCOUNT, 0, 0, SMTO_ABORTIFHUNG, ForwardTimeout, &count);
        for (DWORD_PTR i = 0; i < count; i++)
        {
            DWORD_PTR done = 0;
            TBBUTTON button{};
            ExplorerIcon entry{};
            if (!SendMessageTimeoutW(toolbars[bar], TB_GETBUTTON, i, reinterpret_cast<LPARAM>(buffer), SMTO_ABORTIFHUNG, ForwardTimeout, &done) ||
                !done || !ReadProcessMemory(process, buffer, &button, sizeof button, nullptr) ||
                !ReadProcessMemory(process, reinterpret_cast<const void*>(button.dwData), &entry, sizeof entry, nullptr) || !IsWindow(entry.owner))
                continue;

            const int known = find(entry.owner, entry.id, {});
            TrayIcon icon = known < 0 ? TrayIcon{} : icons_[known];
            icon.owner = entry.owner;
            icon.id = entry.id;
            icon.callback = entry.callback;
            icon.version = entry.version;
            icon.hidden = button.fsState & TBSTATE_HIDDEN;
            icon.tip = bounded(entry.tip);
            if (known < 0)
                icon.path = processPath(entry.owner);
            Image image = imageFromIcon(entry.icon, iconSize_);
            if (image.empty() && icon.icon.empty()) // the program already destroyed its own: until it changes it, use the executable's
                image = imageFromFile(icon.path, 0, iconSize_);
            if (!image.empty())
                setIcon(icon, std::move(image));
            if (!promotedSaved_ && bar == 0 && !icon.hidden)
                promoted_.push_back(icon.key());
            icon.promoted = std::find(promoted_.begin(), promoted_.end(), icon.key()) != promoted_.end();
            found.push_back(std::move(icon));
        }
    }
    if (buffer)
    {
        VirtualFreeEx(process, buffer, 0, MEM_RELEASE);
        icons_ = std::move(found);
    }
    if (process)
        CloseHandle(process);
    shell.trayChanged();
}

void Tray::dropDead()
{
    if (std::erase_if(icons_, [](const TrayIcon& icon) { return !IsWindow(icon.owner); }))
        shell.trayChanged();
}

void Tray::sendMouse(int index, UINT message, POINT point) const
{
    const TrayIcon& icon = icons_[index];
    if (!icon.callback)
        return;
    DWORD processId = 0;
    GetWindowThreadProcessId(icon.owner, &processId);
    if (message != WM_MOUSEMOVE)
        AllowSetForegroundWindow(processId); // so it can bring its menu or window to the front

    sendEvent(icon, message, point);
    if (icon.version >= NOTIFYICON_VERSION && message == WM_LBUTTONUP)
        sendEvent(icon, NIN_SELECT, point);
    if (icon.version >= NOTIFYICON_VERSION && message == WM_RBUTTONUP)
        sendEvent(icon, WM_CONTEXTMENU, point);
}

void Tray::sendEvent(const TrayIcon& icon, UINT event, POINT point) const
{
    // The bar's own icons get theirs through the queue: otherwise they would be handled in the middle of what is being done.
    const auto send = GetWindowThreadProcessId(icon.owner, nullptr) == GetCurrentThreadId() ? PostMessageW : SendNotifyMessageW;
    if (icon.version >= NOTIFYICON_VERSION_4)
        send(icon.owner, icon.callback, MAKEWPARAM(point.x, point.y), MAKELPARAM(event, icon.id));
    else
        send(icon.owner, icon.callback, icon.id, event);
}

void Tray::sendNoticeEvent(HWND owner, UINT id, UINT event) const
{
    const int index = find(owner, id, {});
    if (index < 0 || !icons_[index].callback)
        return;
    if (event == NIN_BALLOONUSERCLICK)
    {
        DWORD processId = 0;
        GetWindowThreadProcessId(owner, &processId);
        AllowSetForegroundWindow(processId);
    }
    sendEvent(icons_[index], event, {});
}

void Tray::setOwn(HWND control, UINT callback, UINT id, const std::wstring& tip, Image image)
{
    int index = find(control, id, {});
    if (index < 0)
    {
        TrayIcon added;
        added.owner = control;
        added.id = id;
        added.callback = callback;
        added.path = L"system";
        added.promoted = std::find(promoted_.begin(), promoted_.end(), added.key()) != promoted_.end();
        // Before the programs' icons, and in order among themselves.
        index = static_cast<int>(std::count_if(icons_.begin(), icons_.end(), [&](const TrayIcon& icon) { return icon.owner == control && icon.id < id; }));
        icons_.insert(icons_.begin() + index, std::move(added));
    }
    icons_[index].tip = tip;
    setIcon(icons_[index], std::move(image));
    shell.trayChanged();
}

void Tray::removeOwn(HWND control, UINT id)
{
    if (const int index = find(control, id, {}); index >= 0)
    {
        icons_.erase(icons_.begin() + index);
        shell.trayChanged();
    }
}

void Tray::setPromoted(int index, bool promoted)
{
    TrayIcon& icon = icons_[index];
    icon.promoted = promoted;
    std::erase(promoted_, icon.key());
    if (promoted)
        promoted_.push_back(icon.key());
    promotedSaved_ = true;
    writeList(SettingsKey, PromotedValue, promoted_);
    shell.trayChanged();
}
