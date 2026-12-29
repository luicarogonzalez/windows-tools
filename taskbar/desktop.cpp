#include "desktop.h"
#include "change_server.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include <algorithm>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::ComPtr;

namespace
{
constexpr wchar_t HiddenIconsKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\HideDesktopIcons\\NewStartPanel";
constexpr wchar_t RecycleBin[] = L"{645FF040-5081-101B-9F08-00AA002F954E}", UserFolder[] = L"{59031A47-3F72-44A7-89C5-5595FE6B30EE}";
constexpr wchar_t OptionsValue[] = L"IconOptions", SizeValue[] = L"IconSize";
constexpr UINT GetBrowserMessage = WM_USER + 7; // what the view sends to ask its window for the IShellBrowser
constexpr DWORD FixedOptions = FWF_DESKTOP | FWF_TRANSPARENT | FWF_NOCLIENTEDGE | FWF_NOSCROLL, ChosenOptions = FWF_AUTOARRANGE | FWF_SNAPTOGRID;

enum Timer : UINT_PTR { PlaceTimer = 1, SaveTimer };
constexpr UINT PlaceDelay = 50, SaveDelay = 1000;
constexpr int MaxPlaceTicks = 100;

struct Icon
{
    PITEMID_CHILD id;
    std::wstring name;
    POINT place;
};

class Desktop final : IShellBrowser, ICommDlgBrowser, IServiceProvider
{
public:
    bool create();
    void run();

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK listProc(HWND list, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR desktop);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void fit();
    void loadWallpaper();
    void paint(HDC target);

    /// Positions are saved per screen size: when a monitor is plugged back in, the icons return to their places.
    std::wstring placesValue() const { return L"Icons " + std::to_wstring(size_.cx) + L"x" + std::to_wstring(size_.cy); }
    std::vector<Icon> icons() const;
    void placeIcons();
    void saveIcons();

    // The object lives as long as the process, so it does not count references.
    STDMETHODIMP QueryInterface(REFIID id, void** result) override;
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }

    STDMETHODIMP QueryService(REFGUID service, REFIID id, void** result) override;

    STDMETHODIMP GetWindow(HWND* window) override { *window = window_; return S_OK; }
    STDMETHODIMP ContextSensitiveHelp(BOOL) override { return S_OK; }
    STDMETHODIMP InsertMenusSB(HMENU, LPOLEMENUGROUPWIDTHS) override { return E_NOTIMPL; }
    STDMETHODIMP SetMenuSB(HMENU, HOLEMENU, HWND) override { return E_NOTIMPL; }
    STDMETHODIMP RemoveMenusSB(HMENU) override { return E_NOTIMPL; }
    STDMETHODIMP SetStatusTextSB(LPCOLESTR) override { return S_OK; }
    STDMETHODIMP EnableModelessSB(BOOL) override { return S_OK; }
    STDMETHODIMP TranslateAcceleratorSB(LPMSG, WORD) override { return S_FALSE; }
    STDMETHODIMP BrowseObject(PCUIDLIST_RELATIVE location, UINT flags) override;
    STDMETHODIMP GetViewStateStream(DWORD, IStream**) override { return E_NOTIMPL; }
    STDMETHODIMP GetControlWindow(UINT, HWND*) override { return E_NOTIMPL; }
    STDMETHODIMP SendControlMsg(UINT, UINT, WPARAM, LPARAM, LRESULT*) override { return E_NOTIMPL; }
    STDMETHODIMP QueryActiveShellView(IShellView** view) override { return view_.CopyTo(view); }
    STDMETHODIMP OnViewWindowActive(IShellView*) override { return S_OK; }
    STDMETHODIMP SetToolbarItems(LPTBBUTTONSB, UINT, UINT) override { return E_NOTIMPL; }

    STDMETHODIMP OnDefaultCommand(IShellView*) override { return S_FALSE; } // do the usual thing: open it
    STDMETHODIMP OnStateChange(IShellView*, ULONG) override { return S_OK; }
    STDMETHODIMP IncludeObject(IShellView*, PCUITEMID_CHILD item) override;

    HWND window_ = nullptr, viewWindow_ = nullptr;
    SIZE size_{};
    ComPtr<IShellFolder> folder_;
    ComPtr<IShellView> view_;
    ComPtr<IFolderView2> icons_;
    HDC wallpaper_ = CreateCompatibleDC(nullptr);
    void* pixels_ = nullptr;
    std::wstring userFolder_;
    int placeTicks_ = 0, lastCount_ = -1;
    bool placed_ = false;
};

std::wstring parsingName(IShellFolder& folder, PCUITEMID_CHILD item)
{
    STRRET text;
    PWSTR name = nullptr;
    if (FAILED(folder.GetDisplayNameOf(item, SHGDN_FORPARSING, &text)) || FAILED(StrRetToStrW(&text, item, &name)))
        return {};
    std::wstring result = name;
    CoTaskMemFree(name);
    return result;
}

bool Desktop::create()
{
    WNDCLASSW type{};
    type.lpfnWndProc = windowProc;
    type.lpszClassName = DesktopClass;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&type);
    if (FAILED(SHGetDesktopFolder(&folder_)) ||
        !CreateWindowExW(WS_EX_TOOLWINDOW, DesktopClass, L"Desktop", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, nullptr, nullptr, nullptr, this))
        return false;
    PWSTR profile = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &profile)))
        userFolder_ = profile;
    CoTaskMemFree(profile);
    fit();
    ShowWindow(window_, SW_SHOWNA); // the wallpaper does not wait for the icons

    if (FAILED(folder_->CreateViewObject(window_, IID_PPV_ARGS(&view_))))
        return false;
    FOLDERSETTINGS settings{FVM_ICON, FixedOptions | (readNumber(SettingsKey, OptionsValue, FWF_SNAPTOGRID) & ChosenOptions)};
    RECT area{0, 0, size_.cx, size_.cy};
    if (FAILED(view_->CreateViewWindow(nullptr, &settings, this, &area, &viewWindow_)) || FAILED(view_.As(&icons_)))
        return false;
    ShowWindow(viewWindow_, SW_HIDE); // until every icon is in its place
    fit();
    icons_->SetViewModeAndIconSize(FVM_ICON, static_cast<int>(readNumber(SettingsKey, SizeValue, 48)));
    if (const HWND list = FindWindowExW(viewWindow_, nullptr, WC_LISTVIEWW, nullptr))
        SetWindowSubclass(list, listProc, 0, reinterpret_cast<DWORD_PTR>(this));
    view_->UIActivate(SVUIA_ACTIVATE_NOFOCUS);
    SetTimer(window_, PlaceTimer, PlaceDelay, nullptr);
    return true;
}

void Desktop::run()
{
    for (MSG message; GetMessageW(&message, nullptr, 0, 0) > 0;)
        if (!view_ || view_->TranslateAccelerator(&message) != S_OK) // F2, Del, Ctrl+C…
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
}

LRESULT CALLBACK Desktop::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE)
    {
        auto* desktop = static_cast<Desktop*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        desktop->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(desktop));
    }
    auto* desktop = reinterpret_cast<Desktop*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return desktop ? desktop->handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Desktop::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == backdropReadyMessage())
    {
        loadWallpaper();
        RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        return 0;
    }
    switch (message)
    {
    case GetBrowserMessage:
        return reinterpret_cast<LRESULT>(static_cast<IShellBrowser*>(this));

    case WM_ERASEBKGND:
    case WM_PRINTCLIENT: // the view is transparent and asks this window for the background
        paint(reinterpret_cast<HDC>(wParam));
        return TRUE;

    case WM_WINDOWPOSCHANGING: // always behind everything, even when clicked
    {
        auto& position = *reinterpret_cast<WINDOWPOS*>(lParam);
        position.hwndInsertAfter = HWND_BOTTOM;
        position.flags &= ~SWP_NOZORDER;
        return 0;
    }

    case WM_SETFOCUS:
        if (view_)
            view_->UIActivate(SVUIA_ACTIVATE_FOCUS);
        return 0;

    case WM_SYSCOMMAND: // Alt+F4 must not leave the screen without a desktop
        return (wParam & 0xFFF0) == SC_CLOSE ? 0 : DefWindowProcW(window_, message, wParam, lParam);

    case WM_DISPLAYCHANGE:
        fit();
        startHelper(L"--backdrop");
        placed_ = false;
        placeTicks_ = 0;
        SetTimer(window_, PlaceTimer, PlaceDelay, nullptr);
        return 0;

    case WM_SETTINGCHANGE:
        if (wParam == SPI_SETWORKAREA)
            fit();
        break;

    case WM_TIMER:
        if (wParam == PlaceTimer)
            placeIcons();
        else if (wParam == SaveTimer)
        {
            KillTimer(window_, SaveTimer);
            saveIcons();
        }
        return 0;

    case WM_DESTROY:
        if (KillTimer(window_, SaveTimer)) // there was an unsaved change
            saveIcons();
        if (view_)
        {
            view_->UIActivate(SVUIA_DEACTIVATE);
            view_->DestroyViewWindow();
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK Desktop::listProc(HWND list, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR desktop)
{
    const LRESULT result = DefSubclassProc(list, message, wParam, lParam);
    if (message == LVM_SETITEMPOSITION || message == LVM_SETITEMPOSITION32 || message == LVM_ARRANGE)
        if (const auto& self = *reinterpret_cast<const Desktop*>(desktop); self.placed_)
            SetTimer(self.window_, SaveTimer, SaveDelay, nullptr); // several usually move at once: save only once
    return result;
}

void Desktop::fit()
{
    const RECT screens = allScreens();
    const SIZE size{screens.right - screens.left, screens.bottom - screens.top};
    SetWindowPos(window_, HWND_BOTTOM, screens.left, screens.top, size.cx, size.cy, SWP_NOACTIVATE);
    if (size.cx != size_.cx || size.cy != size_.cy)
    {
        size_ = size;
        loadWallpaper();
    }
    // The icons reach down to the bar, not under it.
    LONG bottom = 0;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, RECT*, LPARAM lowest) -> BOOL {
        MONITORINFO info{sizeof info};
        GetMonitorInfoW(monitor, &info);
        *reinterpret_cast<LONG*>(lowest) = std::max(*reinterpret_cast<LONG*>(lowest), info.rcWork.bottom);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&bottom));
    SetWindowPos(viewWindow_, nullptr, 0, 0, size.cx, bottom - screens.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

void Desktop::loadWallpaper()
{
    // The image is read directly from the file: Windows can drop that memory whenever it wants, at no cost to anyone.
    static const HGDIOBJ empty = GetCurrentObject(wallpaper_, OBJ_BITMAP);
    DeleteObject(SelectObject(wallpaper_, empty));
    pixels_ = nullptr;
    const HANDLE file = CreateFileW(wallpaperFile(size_).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    LARGE_INTEGER bytes{};
    GetFileSizeEx(file, &bytes);
    if (const HANDLE section = bytes.QuadPart == 4LL * size_.cx * size_.cy ? CreateFileMappingW(file, nullptr, PAGE_READWRITE, 0, 0, nullptr) : nullptr)
    {
        BITMAPINFO info{};
        info.bmiHeader = {sizeof info.bmiHeader, size_.cx, -size_.cy, 1, 32, BI_RGB};
        if (const HBITMAP bitmap = CreateDIBSection(wallpaper_, &info, DIB_RGB_COLORS, &pixels_, section, 0))
            SelectObject(wallpaper_, bitmap);
        CloseHandle(section);
    }
    CloseHandle(file);
}

void Desktop::paint(HDC target)
{
    if (!pixels_)
    {
        const RECT all{0, 0, size_.cx, size_.cy};
        FillRect(target, &all, GetSysColorBrush(COLOR_DESKTOP));
        return;
    }
    BitBlt(target, 0, 0, size_.cx, size_.cy, wallpaper_, 0, 0, SRCCOPY);
    GdiFlush();
    VirtualUnlock(pixels_, 4ULL * size_.cx * size_.cy); // takes it out of this process's memory until next time
}

std::vector<Icon> Desktop::icons() const
{
    std::vector<Icon> result;
    int count = 0;
    icons_->ItemCount(SVGIO_ALLVIEW, &count);
    for (int i = 0; i < count; i++)
    {
        Icon icon{};
        if (FAILED(icons_->Item(i, &icon.id)))
            continue;
        icons_->GetItemPosition(icon.id, &icon.place);
        icon.name = parsingName(*folder_.Get(), icon.id);
        result.push_back(std::move(icon));
    }
    return result;
}

void Desktop::placeIcons()
{
    // The view fills up gradually: wait for the count to stop growing.
    int count = 0;
    icons_->ItemCount(SVGIO_ALLVIEW, &count);
    if ((count == 0 || count != lastCount_) && ++placeTicks_ < MaxPlaceTicks)
    {
        lastCount_ = count;
        return;
    }
    KillTimer(window_, PlaceTimer);

    std::vector<Icon> all = icons();
    std::vector<POINT> free; // the places the view gave them, for those without a saved one
    std::vector<PCUITEMID_CHILD> ids;
    std::vector<POINT> places;
    for (const Icon& icon : all)
        free.push_back(icon.place);
    auto take = [&](const Icon& icon, POINT place) {
        std::erase_if(free, [&](POINT other) { return other.x == place.x && other.y == place.y; });
        ids.push_back(icon.id);
        places.push_back(place);
    };
    const std::vector<std::wstring> saved = readList(SettingsKey, placesValue().c_str()).value_or(std::vector<std::wstring>{});
    std::vector<const Icon*> unknown;
    for (const Icon& icon : all)
    {
        const auto entry = std::find_if(saved.begin(), saved.end(), [&](const std::wstring& line) {
            const size_t name = line.find(L'|');
            return name != std::wstring::npos && sameText(line.substr(name + 1), icon.name);
        });
        POINT place;
        if (entry != saved.end() && swscanf_s(entry->c_str(), L"%ld,%ld", &place.x, &place.y) == 2)
            take(icon, place);
        else
            unknown.push_back(&icon);
    }
    if (!ids.empty())
    {
        for (const Icon* icon : unknown)
            if (!free.empty())
                take(*icon, POINT(free.front()));
        icons_->SelectAndPositionItems(static_cast<UINT>(ids.size()), ids.data(), places.data(), SVSI_POSITIONITEM);
    }
    for (const Icon& icon : all)
        CoTaskMemFree(icon.id);
    ShowWindow(viewWindow_, SW_SHOWNA);
    placed_ = true;
}

void Desktop::saveIcons()
{
    std::vector<std::wstring> lines;
    for (const Icon& icon : icons())
    {
        lines.push_back(std::to_wstring(icon.place.x) + L"," + std::to_wstring(icon.place.y) + L"|" + icon.name);
        CoTaskMemFree(icon.id);
    }
    writeList(SettingsKey, placesValue().c_str(), lines);
    DWORD options = 0;
    FOLDERVIEWMODE mode;
    int iconSize = 0;
    if (SUCCEEDED(icons_->GetCurrentFolderFlags(&options)))
        RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, OptionsValue, REG_DWORD, &(options &= ChosenOptions), sizeof options);
    if (SUCCEEDED(icons_->GetViewModeAndIconSize(&mode, &iconSize)))
        RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, SizeValue, REG_DWORD, &iconSize, sizeof iconSize);
}

STDMETHODIMP Desktop::QueryInterface(REFIID id, void** result)
{
    if (id == IID_IUnknown || id == IID_IOleWindow || id == IID_IShellBrowser)
        *result = static_cast<IShellBrowser*>(this);
    else if (id == IID_ICommDlgBrowser)
        *result = static_cast<ICommDlgBrowser*>(this);
    else if (id == IID_IServiceProvider)
        *result = static_cast<IServiceProvider*>(this);
    else
        return *result = nullptr, E_NOINTERFACE;
    return S_OK;
}

STDMETHODIMP Desktop::QueryService(REFGUID service, REFIID id, void** result)
{
    *result = nullptr;
    return service == SID_STopLevelBrowser || service == SID_SShellBrowser ? QueryInterface(id, result) : E_NOINTERFACE;
}

STDMETHODIMP Desktop::BrowseObject(PCUIDLIST_RELATIVE location, UINT)
{
    // A folder does not open in here but in its own window.
    SHELLEXECUTEINFOW info{sizeof info};
    info.fMask = SEE_MASK_IDLIST;
    info.lpIDList = const_cast<ITEMIDLIST*>(reinterpret_cast<const ITEMIDLIST*>(location));
    info.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&info) ? S_OK : E_FAIL;
}

STDMETHODIMP Desktop::IncludeObject(IShellView*, PCUITEMID_CHILD item)
{
    // This PC, Network and the like only show if chosen in "Desktop Icon Settings". The Recycle Bin does, unless it is removed.
    std::wstring name = parsingName(*folder_.Get(), item);
    if (name.starts_with(L"::"))
        name.erase(0, 2);
    else if (sameText(name, userFolder_)) // the personal folder is the only one of them that reports its path
        name = UserFolder;
    else
        return S_OK;
    return readNumber(HiddenIconsKey, name.c_str(), sameText(name, RecycleBin) ? 0 : 1) ? S_FALSE : S_OK;
}
}

std::wstring wallpaperFile(SIZE size)
{
    PWSTR folder = nullptr;
    SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &folder);
    const std::wstring own = std::wstring(folder ? folder : L"") + L"\\Taskbar";
    CoTaskMemFree(folder);
    CreateDirectoryW(own.c_str(), nullptr);
    return own + L"\\wallpaper-" + std::to_wstring(size.cx) + L"x" + std::to_wstring(size.cy) + L".bgrx";
}

RECT allScreens()
{
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    return {left, top, left + GetSystemMetrics(SM_CXVIRTUALSCREEN), top + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
}

void runDesktop()
{
    if (FindWindowW(DesktopClass, nullptr))
        return;
    waitForChangeServer();
    static Desktop desktop;
    if (!desktop.create())
        return;
    startHelper(L"--backdrop"); // in case it changed while nobody was watching
    desktop.run();
}
