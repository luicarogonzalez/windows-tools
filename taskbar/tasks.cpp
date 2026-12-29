#include "tasks.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <propkey.h> // after shlobj.h, which it depends on
#include <propvarutil.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "version.lib")

using Microsoft::WRL::ComPtr;

namespace
{
constexpr wchar_t TaskbandKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Taskband";
constexpr wchar_t PinsValue[] = L"Pinned";
constexpr wchar_t ExplorerId[] = L"Microsoft.Windows.Explorer";

std::wstring expand(const wchar_t* text)
{
    wchar_t result[1024];
    const DWORD length = ExpandEnvironmentStringsW(text, result, ARRAYSIZE(result));
    return length && length <= ARRAYSIZE(result) ? result : text;
}

std::wstring fileTitle(const std::wstring& path)
{
    const size_t start = path.find_last_of(L'\\') + 1, end = path.find_last_of(L'.');
    return path.substr(start, end == std::wstring::npos || end < start ? end : end - start);
}

/// Fills in the program and its icon from a shortcut.
Image readShortcut(App& app, int iconSize)
{
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&file)) || FAILED(file->Load(app.launch.c_str(), STGM_READ)))
        return {};

    wchar_t text[1024] = L"";
    if (link->GetPath(text, ARRAYSIZE(text), nullptr, SLGP_RAWPATH) == S_OK)
        app.identity.path = expand(text);

    ComPtr<IPropertyStore> store;
    PROPVARIANT value;
    if (SUCCEEDED(link.As(&store)) && SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)))
    {
        if (value.vt == VT_LPWSTR)
            app.identity.id = value.pwszVal;
        PropVariantClear(&value);
    }
    if (sameText(app.identity.id, ExplorerId)) // its shortcut does not say which executable it points to
        app.identity.path = expand(L"%windir%\\explorer.exe");

    int index = 0;
    text[0] = L'\0';
    link->GetIconLocation(text, ARRAYSIZE(text), &index);
    Image icon = imageFromFile(expand(text), index, iconSize);
    return icon.empty() ? imageFromFile(app.identity.path, 0, iconSize) : icon;
}

ULONGLONG processStart(HWND window)
{
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    FILETIME start{}, unused;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId))
    {
        GetProcessTimes(process, &start, &unused, &unused, &unused);
        CloseHandle(process);
    }
    return static_cast<ULONGLONG>(start.dwHighDateTime) << 32 | start.dwLowDateTime;
}

std::wstring launchTarget(const Identity& identity)
{
    return identity.isStoreApp() ? AppsFolder + identity.id : identity.path;
}
}

std::vector<std::wstring> parseTaskband(const std::vector<BYTE>& favorites)
{
    // For each pinned program: a 0 byte, the length and its location as Windows stores it (PIDL). Ends with 0xFF.
    constexpr size_t Header = 1 + sizeof(DWORD);
    std::vector<std::wstring> targets;
    for (size_t at = 0; at + Header < favorites.size() && favorites[at] == 0;)
    {
        DWORD length;
        std::memcpy(&length, &favorites[at + 1], sizeof length);
        at += Header;
        if (length == 0 || length > favorites.size() - at)
            break;
        std::vector<BYTE> location(favorites.begin() + at, favorites.begin() + at + length);
        location.resize(length + sizeof(USHORT)); // in case the end mark is missing
        at += length;

        PWSTR name = nullptr;
        if (FAILED(SHGetNameFromIDList(reinterpret_cast<PCIDLIST_ABSOLUTE>(location.data()), SIGDN_DESKTOPABSOLUTEPARSING, &name)))
            continue;
        std::wstring target = name;
        CoTaskMemFree(name);
        if (target.find(L'\\') == std::wstring::npos) // for a Store app it only gives its identifier
            target = AppsFolder + target;
        targets.push_back(target);
    }
    return targets;
}

std::wstring displayName(const App& app)
{
    if (!app.name.empty())
        return app.name;
    if (app.identity.isStoreApp())
    {
        ComPtr<IShellItem> item;
        PWSTR name = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName((AppsFolder + app.identity.id).c_str(), nullptr, IID_PPV_ARGS(&item))) &&
            SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)))
        {
            std::wstring result = name;
            CoTaskMemFree(name);
            return result;
        }
    }

    const std::wstring& path = app.identity.path;
    DWORD unused;
    std::vector<BYTE> version(GetFileVersionInfoSizeW(path.c_str(), &unused));
    struct Translation { WORD language, codePage; }* translation;
    UINT size;
    if (!version.empty() && GetFileVersionInfoW(path.c_str(), 0, static_cast<DWORD>(version.size()), version.data()) &&
        VerQueryValueW(version.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translation), &size) && size >= sizeof *translation)
    {
        wchar_t entry[64];
        wsprintfW(entry, L"\\StringFileInfo\\%04x%04x\\FileDescription", translation->language, translation->codePage);
        const wchar_t* description;
        if (VerQueryValueW(version.data(), entry, reinterpret_cast<void**>(const_cast<wchar_t**>(&description)), &size) && size > 1 &&
            std::wstring(description).find_first_not_of(L' ') != std::wstring::npos)
            return description;
    }
    if (!path.empty())
        return fileTitle(path);
    return app.windows.empty() ? L"" : windowTitle(app.windows.front());
}

HWND windowAfter(HWND active, const std::vector<HWND>& windows)
{
    const auto found = std::find(windows.begin(), windows.end(), active);
    if (found == windows.end())
        return nullptr;
    return found + 1 == windows.end() ? windows.front() : *(found + 1);
}

void TaskList::load(int iconSize)
{
    iconSize_ = iconSize;
    apps_.clear();

    // Until they are changed from this bar, the pinned programs are the Windows taskbar's.
    const auto saved = readList(SettingsKey, PinsValue);
    for (const std::wstring& target : saved ? *saved : parseTaskband(readBinary(TaskbandKey, L"Favorites")))
    {
        App app;
        app.launch = target;
        app.pinned = true;
        Image icon;
        const std::wstring storePrefix = AppsFolder;
        if (endsWith(target, L".lnk"))
        {
            app.name = fileTitle(target);
            icon = readShortcut(app, iconSize_);
        }
        else if (sameText(target.substr(0, storePrefix.size()), storePrefix))
        {
            app.identity.id = target.substr(storePrefix.size());
            icon = imageFromStoreApp(app.identity.id, iconSize_);
        }
        else
        {
            app.identity.path = target;
            icon = imageFromFile(target, 0, iconSize_);
        }
        if (icon.empty() && !app.identity.isStoreApp() && !PathFileExistsW(target.c_str()))
            continue; // the program no longer exists
        setIcon(app, std::move(icon));
        apps_.push_back(std::move(app));
    }

    std::vector<HWND> open;
    EnumWindows([](HWND window, LPARAM list) -> BOOL {
        reinterpret_cast<std::vector<HWND>*>(list)->push_back(window);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&open));
    // As if they had been added as they were opened: by the program's age and, within one, from back
    // to front.
    std::reverse(open.begin(), open.end());
    std::erase_if(open, [](HWND window) { return !belongsOnBar(window); });
    std::vector<std::pair<ULONGLONG, HWND>> byAge;
    for (HWND window : open)
        byAge.emplace_back(processStart(window), window);
    std::stable_sort(byAge.begin(), byAge.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [start, window] : byAge)
        update(window);
    setActive(GetForegroundWindow());
}

const App* TaskList::appOf(HWND window) const
{
    for (const App& app : apps_)
        if (std::find(app.windows.begin(), app.windows.end(), window) != app.windows.end())
            return &app;
    return nullptr;
}

bool TaskList::update(HWND window)
{
    if (!belongsOnBar(window))
        return remove(window);
    if (appOf(window))
        return false;

    Identity identity = identify(window);
    auto app = std::find_if(apps_.begin(), apps_.end(), [&](const App& a) { return a.identity.matches(identity); });
    if (app == apps_.end())
    {
        App added;
        added.launch = launchTarget(identity);
        setIcon(added, identity.isStoreApp() ? imageFromStoreApp(identity.id, iconSize_) : imageFromFile(identity.path, 0, iconSize_));
        added.identity = std::move(identity);
        app = apps_.insert(apps_.end(), std::move(added));
    }
    app->windows.push_back(window);
    return true;
}

bool TaskList::remove(HWND window)
{
    App* app = find(window);
    if (!app)
        return false;
    std::erase(app->windows, window);
    std::erase(flashing_, window);
    std::erase_if(reports_, [&](const WindowReport& report) { return report.window == window; });
    if (app->windows.empty() && !app->pinned)
        apps_.erase(apps_.begin() + (app - apps_.data()));
    if (active_ == window)
        active_ = nullptr;
    return true;
}

void TaskList::setActive(HWND window)
{
    if (window && !appOf(window)) // a dialog box: the window it depends on is what counts
        window = GetAncestor(window, GA_ROOTOWNER);
    active_ = window;
    std::erase(flashing_, window);
}

void TaskList::setFlashing(HWND window)
{
    if (window != active_ && appOf(window) && std::find(flashing_.begin(), flashing_.end(), window) == flashing_.end())
        flashing_.push_back(window);
}

bool TaskList::isFlashing(const App& app) const
{
    return std::any_of(flashing_.begin(), flashing_.end(), [&](HWND window) {
        return std::find(app.windows.begin(), app.windows.end(), window) != app.windows.end();
    });
}

WindowReport* TaskList::report(HWND window)
{
    if (!appOf(window))
        return nullptr;
    const auto found = std::find_if(reports_.begin(), reports_.end(), [&](const WindowReport& report) { return report.window == window; });
    return found != reports_.end() ? &*found : &reports_.emplace_back(WindowReport{window});
}

void TaskList::setBadge(HWND window, Image badge)
{
    WindowReport* changed = report(window);
    if (!changed || changed->badge.pixels == badge.pixels)
        return;
    changed->badge = std::move(badge);
    changed->badgeVersion = ++nextIconVersion_;
}

void TaskList::setProgress(HWND window, int value)
{
    WindowReport* changed = report(window);
    if (!changed)
        return;
    changed->progress = std::clamp(value, 0, 0xFFFF);
    if (changed->progressState == TBPF_NOPROGRESS || changed->progressState == TBPF_INDETERMINATE)
        changed->progressState = TBPF_NORMAL;
}

void TaskList::setProgressState(HWND window, int state)
{
    if (WindowReport* changed = report(window))
        changed->progressState = state;
}

const WindowReport* TaskList::badgeOf(const App& app) const
{
    const WindowReport* latest = nullptr;
    for (const WindowReport& report : reports_)
        if (!report.badge.empty() && (!latest || report.badgeVersion > latest->badgeVersion) && appOf(report.window) == &app)
            latest = &report;
    return latest;
}

const WindowReport* TaskList::progressOf(const App& app) const
{
    for (const WindowReport& report : reports_)
        if (report.progressState != TBPF_NOPROGRESS && appOf(report.window) == &app)
            return &report;
    return nullptr;
}

bool TaskList::usesWindowIcon(HWND window) const
{
    const App* app = appOf(window);
    return app && !app->pinned && !app->identity.isStoreApp();
}

bool TaskList::offerIcon(HWND window, HICON icon)
{
    App* app = find(window);
    if (!app || !icon || icon == app->seenIcon)
        return false;
    app->seenIcon = icon;

    // The executable's looks sharper because it comes in the exact size. The window's is only used if it is a different image.
    const Image shown = imageFromIcon(icon);
    if (shown.empty() || looksLike(shown, imageFromFile(app->identity.path, 0, shown.size)))
        return false;
    setIcon(*app, resize(shown, iconSize_));
    return true;
}

void TaskList::setIcon(App& app, Image icon)
{
    app.icon = std::move(icon);
    app.iconVersion = ++nextIconVersion_;
}

void TaskList::setPinned(size_t index, bool pinned)
{
    App& app = apps_[index];
    app.pinned = pinned;
    if (!pinned && app.windows.empty())
        apps_.erase(apps_.begin() + index);
    savePins();
}

void TaskList::move(size_t from, size_t to)
{
    const auto first = apps_.begin();
    if (from < to)
        std::rotate(first + from, first + from + 1, first + to + 1);
    else
        std::rotate(first + to, first + from, first + from + 1);
}

void TaskList::savePins() const
{
    std::vector<std::wstring> pins;
    for (const App& app : apps_)
        if (app.pinned)
            pins.push_back(app.launch);
    writeList(SettingsKey, PinsValue, pins);
}
