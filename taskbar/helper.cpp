#include "helper.h"
#include "change_server.h"
#include "desktop.h"
#include "status.h"
#include "image.h"
#include "startup.h"
#include "store.h"

#include <mmsystem.h>
#include <objidl.h>
#include <powrprof.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace Gdiplus { using std::max; using std::min; }
#include <gdiplus.h>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "powrprof.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

namespace
{
constexpr wchar_t ThemeKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";

/// The default sound of the Windows sound scheme, through whatever output is chosen right now.
void playDefaultSound()
{
    // Loaded here and not when linking the program: otherwise the bar would always have it in memory too.
    const HMODULE library = LoadLibraryExW(L"winmm.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (const auto play = reinterpret_cast<decltype(&PlaySoundW)>(library ? GetProcAddress(library, "PlaySoundW") : nullptr))
        play(reinterpret_cast<const wchar_t*>(UINT_PTR{SND_ALIAS_SYSTEMDEFAULT}), nullptr, SND_ALIAS_ID | SND_SYSTEM | SND_NODEFAULT | SND_SYNC);
}

void open(const wchar_t* target, const wchar_t* verb)
{
    if (!verb && opensStoreApp(target))
    {
        const std::wstring name = target;
        if (name.starts_with(AppsFolder) && openStoreApp(name.substr(ARRAYSIZE(AppsFolder) - 1)))
            return;
        prepareStoreApps();
    }

    std::wstring folder = target;
    folder.resize(folder.find(L":\\") == 1 ? folder.find_last_of(L'\\') : 0);

    AllowSetForegroundWindow(ASFW_ANY);
    SHELLEXECUTEINFOW info{sizeof info};
    info.fMask = SEE_MASK_NOASYNC;
    info.lpVerb = verb;
    info.lpFile = target;
    info.lpDirectory = folder.empty() ? nullptr : folder.c_str();
    info.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&info);
}

void showRunDialog()
{
    // The Windows "Run" dialog. It is only exported by number, without a name.
    constexpr int RunFileDialog = 61;
    using RunFileDialogFunction = void(WINAPI*)(HWND, HICON, const wchar_t*, const wchar_t*, const wchar_t*, UINT);
    AllowSetForegroundWindow(ASFW_ANY);
    if (auto show = reinterpret_cast<RunFileDialogFunction>(GetProcAddress(GetModuleHandleW(L"shell32.dll"), MAKEINTRESOURCEA(RunFileDialog))))
        show(nullptr, nullptr, nullptr, nullptr, nullptr, 0);
}

void changePower(const std::wstring& action)
{
    auto shutdown = [](const wchar_t* options) { ShellExecuteW(nullptr, nullptr, L"shutdown.exe", options, nullptr, SW_HIDE); };
    if (action == L"lock")
        LockWorkStation();
    else if (action == L"sign-out")
        ExitWindowsEx(EWX_LOGOFF, SHTDN_REASON_FLAG_PLANNED);
    else if (action == L"sleep")
        SetSuspendState(FALSE, FALSE, FALSE);
    else if (action == L"restart")
        shutdown(L"/r /t 0");
    else if (action == L"shut-down")
        shutdown(L"/s /hybrid /t 0");
}

struct DesktopItem
{
    PIDLIST_ABSOLUTE location;
    std::wstring name;
    bool isFolder;
    Image icon;
};

Image smallIcon(PCIDLIST_ABSOLUTE location)
{
    SHFILEINFOW info{};
    if (!SHGetFileInfoW(reinterpret_cast<const wchar_t*>(location), 0, &info, sizeof info, SHGFI_PIDL | SHGFI_ICON | SHGFI_SMALLICON))
        return {};
    Image image = imageFromIcon(info.hIcon);
    DestroyIcon(info.hIcon);
    return image;
}

std::vector<DesktopItem> desktopItems()
{
    std::vector<DesktopItem> items;
    ComPtr<IShellFolder> desktop;
    ComPtr<IEnumIDList> list;
    if (FAILED(SHGetDesktopFolder(&desktop)) || desktop->EnumObjects(nullptr, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS, &list) != S_OK)
        return items;
    for (PITEMID_CHILD child; list->Next(1, &child, nullptr) == S_OK;)
    {
        PWSTR name = nullptr;
        SFGAOF attributes = SFGAO_FOLDER | SFGAO_STREAM; // .zip files are both things, and go with the files
        PCUITEMID_CHILD item = child;
        if (SUCCEEDED(SHGetNameFromIDList(child, SIGDN_NORMALDISPLAY, &name)) && SUCCEEDED(desktop->GetAttributesOf(1, &item, &attributes)))
            items.push_back({child, name, (attributes & SFGAO_FOLDER) && !(attributes & SFGAO_STREAM), smallIcon(child)});
        CoTaskMemFree(name);
    }
    std::stable_sort(items.begin(), items.end(), [](const DesktopItem& a, const DesktopItem& b) {
        return a.isFolder != b.isFolder ? a.isFolder : CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE | SORT_DIGITSASNUMBERS,
                                                                       a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
    return items;
}

/// A menu in columns that looks like the bar. Windows draws multi-column menus in the old style and without
/// transparency in the icons, so each item is drawn here.
class DesktopMenu
{
public:
    explicit DesktopMenu(POINT point);
    ~DesktopMenu();
    void show();

private:
    static constexpr int MaxNameWidth = 260, Gap = 8;

    static LRESULT CALLBACK ownerProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    void measure(MEASUREITEMSTRUCT& item) const;
    void draw(const DRAWITEMSTRUCT& item) const;

    POINT point_;
    std::vector<DesktopItem> items_ = desktopItems();
    HWND owner_;
    int dpi_, iconSize_;
    HFONT font_;
    const bool dark_ = readNumber(ThemeKey, L"SystemUsesLightTheme", 0) == 0;
    const COLORREF background_ = dark_ ? RGB(43, 43, 43) : RGB(238, 238, 238), text_ = dark_ ? RGB(255, 255, 255) : RGB(0, 0, 0);
};

DesktopMenu::DesktopMenu(POINT point) : point_(point)
{
    WNDCLASSW type{};
    type.lpfnWndProc = ownerProc;
    type.lpszClassName = L"TaskbarDesktopMenu";
    RegisterClassW(&type);
    owner_ = CreateWindowExW(WS_EX_TOOLWINDOW, type.lpszClassName, L"", WS_POPUP, point.x, point.y - 1, 0, 0, nullptr, nullptr, nullptr, nullptr);
    SetWindowLongPtrW(owner_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    dpi_ = GetDpiForWindow(owner_);
    iconSize_ = scale(16);
    font_ = font(scale(12));
}

DesktopMenu::~DesktopMenu()
{
    DestroyWindow(owner_);
}

void DesktopMenu::show()
{
    MONITORINFO monitor{sizeof monitor};
    GetMonitorInfoW(MonitorFromPoint(point_, MONITOR_DEFAULTTONEAREST), &monitor);
    const int rows = std::max<int>(1, (point_.y - monitor.rcMonitor.top - scale(8)) / scale(22));

    HMENU menu = CreatePopupMenu();
    MENUINFO info{sizeof info, MIM_BACKGROUND};
    info.hbrBack = CreateSolidBrush(background_); // Windows deletes it along with the menu
    SetMenuInfo(menu, &info);
    for (int i = 0; i < static_cast<int>(items_.size()); i++)
        AppendMenuW(menu, MF_OWNERDRAW | (i && i % rows == 0 ? MF_MENUBREAK : 0), i + 1, nullptr);

    SetForegroundWindow(owner_);
    const int chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_RIGHTALIGN, point_.x, point_.y, owner_, nullptr);
    DestroyMenu(menu);
    if (!chosen)
        return;
    AllowSetForegroundWindow(ASFW_ANY);
    SHELLEXECUTEINFOW target{sizeof target};
    target.fMask = SEE_MASK_IDLIST | SEE_MASK_NOASYNC;
    target.lpIDList = items_[chosen - 1].location;
    target.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&target);
}

LRESULT CALLBACK DesktopMenu::ownerProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (const auto* menu = reinterpret_cast<const DesktopMenu*>(GetWindowLongPtrW(window, GWLP_USERDATA)))
    {
        if (message == WM_MEASUREITEM)
            return menu->measure(*reinterpret_cast<MEASUREITEMSTRUCT*>(lParam)), TRUE;
        if (message == WM_DRAWITEM)
            return menu->draw(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam)), TRUE;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void DesktopMenu::measure(MEASUREITEMSTRUCT& item) const
{
    item.itemWidth = std::min<int>(textSize(items_[item.itemID - 1].name, font_).cx, scale(MaxNameWidth)) + iconSize_ + scale(3 * Gap);
    item.itemHeight = scale(22);
}

void DesktopMenu::draw(const DRAWITEMSTRUCT& item) const
{
    const DesktopItem& entry = items_[item.itemID - 1];
    const RECT& area = item.rcItem;
    Canvas canvas(item.hDC, area);
    canvas.fill(area, background_);
    if (item.itemState & ODS_SELECTED)
        canvas.fill(area, text_, 38);
    canvas.image(entry.icon, area.left + scale(Gap), area.top + (area.bottom - area.top - iconSize_) / 2, iconSize_);
    canvas.text(entry.name, {area.left + iconSize_ + scale(2 * Gap), area.top, area.right - scale(Gap), area.bottom}, font_, text_,
                DT_LEFT | DT_END_ELLIPSIS);
}

/// The desktop image, the size of all monitors together, written directly to its file.
class WallpaperFile
{
public:
    WallpaperFile() : screens_(allScreens()), width_(screens_.right - screens_.left), height_(screens_.bottom - screens_.top)
    {
        const HANDLE file = CreateFileW(wallpaperFile({width_, height_}).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return;
        if (const HANDLE section = CreateFileMappingW(file, nullptr, PAGE_READWRITE, 0, 4 * width_ * height_, nullptr))
        {
            pixels_ = static_cast<BYTE*>(MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0));
            CloseHandle(section);
        }
        CloseHandle(file);
    }
    ~WallpaperFile()
    {
        if (pixels_)
            UnmapViewOfFile(pixels_);
    }

    void draw(Gdiplus::Image& image, const RECT& monitor, DESKTOP_WALLPAPER_POSITION position, Gdiplus::Color background);

private:
    RECT screens_;
    LONG width_, height_;
    BYTE* pixels_ = nullptr;
};

/// The part of the image that stays visible when Windows fits it to the monitor.
Gdiplus::RectF visiblePart(Gdiplus::Image& image, int width, int height, DESKTOP_WALLPAPER_POSITION position)
{
    const float imageWidth = static_cast<float>(image.GetWidth()), imageHeight = static_cast<float>(image.GetHeight());
    if (position == DWPOS_STRETCH)
        return {0, 0, imageWidth, imageHeight};
    float scale = std::max(width / imageWidth, height / imageHeight); // fill
    if (position == DWPOS_CENTER || position == DWPOS_TILE)
        scale = 1;
    else if (position == DWPOS_FIT)
        scale = std::min(width / imageWidth, height / imageHeight);
    const float shownWidth = width / scale, shownHeight = height / scale;
    return {(imageWidth - shownWidth) / 2, (imageHeight - shownHeight) / 2, shownWidth, shownHeight};
}

void WallpaperFile::draw(Gdiplus::Image& image, const RECT& monitor, DESKTOP_WALLPAPER_POSITION position, Gdiplus::Color background)
{
    if (!pixels_)
        return;
    const int width = monitor.right - monitor.left, height = monitor.bottom - monitor.top, stride = 4 * width_;
    BYTE* corner = pixels_ + stride * (monitor.top - screens_.top) + 4 * (monitor.left - screens_.left);
    Gdiplus::Bitmap target(width, height, stride, PixelFormat32bppRGB, corner);
    Gdiplus::Graphics graphics(&target);
    graphics.Clear(background);
    if (image.GetLastStatus() != Gdiplus::Ok)
        return;
    const Gdiplus::RectF part = visiblePart(image, width, height, position);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics.DrawImage(&image, Gdiplus::RectF(0, 0, static_cast<float>(width), static_cast<float>(height)), part.X, part.Y, part.Width, part.Height, Gdiplus::UnitPixel);
}

void saveBackdrops()
{
    // Imitates the transparency of the Windows taskbar: the wallpaper, heavily blurred and darkened. Since only the
    // wallpaper is ever behind the bar, computing it once is enough, instead of asking Windows for the live effect.
    constexpr int Samples = 64, BlurHeight = 70;
    const bool light = readNumber(ThemeKey, L"SystemUsesLightTheme", 0) != 0;
    const bool transparent = readNumber(ThemeKey, L"EnableTransparency", 1) != 0;
    const COLORREF tint = light ? RGB(238, 238, 238) : RGB(33, 33, 33);
    const int tintAlpha = transparent ? 204 : 255;

    ULONG_PTR token;
    Gdiplus::GdiplusStartupInput startup;
    Gdiplus::GdiplusStartup(&token, &startup, nullptr);
    const HWND desktop = FindWindowW(DesktopClass, nullptr);
    const auto file = desktop ? std::make_unique<WallpaperFile>() : nullptr;
    ComPtr<IDesktopWallpaper> wallpaper;
    UINT monitors = 0;
    if (SUCCEEDED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&wallpaper))))
        wallpaper->GetMonitorDevicePathCount(&monitors);
    for (UINT i = 0; i < monitors; i++)
    {
        PWSTR monitor = nullptr, path = nullptr;
        RECT area{};
        COLORREF background = 0;
        DESKTOP_WALLPAPER_POSITION position = DWPOS_FILL;
        if (FAILED(wallpaper->GetMonitorDevicePathAt(i, &monitor)) || wallpaper->GetMonitorRECT(monitor, &area) != S_OK)
            continue; // a disconnected monitor
        wallpaper->GetWallpaper(monitor, &path);
        wallpaper->GetPosition(&position);
        wallpaper->GetBackgroundColor(&background);

        const Gdiplus::Color behind(GetRValue(background), GetGValue(background), GetBValue(background));
        Gdiplus::Bitmap strip(Samples, 1, PixelFormat32bppRGB);
        {
            Gdiplus::Graphics graphics(&strip);
            graphics.Clear(behind);
            Gdiplus::Bitmap image(path ? path : L"");
            if (file)
                file->draw(image, area, position, behind);
            if (image.GetLastStatus() == Gdiplus::Ok)
            {
                const int height = area.bottom - area.top;
                Gdiplus::RectF part = visiblePart(image, area.right - area.left, height, position);
                part.Y += part.Height * (height - BlurHeight) / height;
                part.Height = part.Height * BlurHeight / height;
                graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
                graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
                graphics.DrawImage(&image, Gdiplus::RectF(0, 0, Samples, 1), part.X, part.Y, part.Width, part.Height, Gdiplus::UnitPixel);
            }
        }
        uint32_t colors[Samples];
        for (int x = 0; x < Samples; x++)
        {
            Gdiplus::Color color;
            strip.GetPixel(x, 0, &color);
            colors[x] = mix(color.GetValue() & 0xFFFFFF, tint, tintAlpha);
        }
        RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, backdropValue(area.left, area.top).c_str(), REG_BINARY, colors, sizeof colors);
        CoTaskMemFree(monitor);
        CoTaskMemFree(path);
    }
    Gdiplus::GdiplusShutdown(token);
    for (HWND window : {FindWindowW(ControlClass, nullptr), desktop})
        if (window)
            PostMessageW(window, backdropReadyMessage(), 0, 0);
}
}

std::wstring backdropValue(int left, int top) { return L"Backdrop " + std::to_wstring(left) + L"," + std::to_wstring(top); }

bool runHelper()
{
    int count;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    const std::wstring command = count > 1 ? arguments[1] : L"";
    if (command == L"--open" && count > 2)
        open(arguments[2], nullptr);
    else if (command == L"--open-admin" && count > 2)
        open(arguments[2], L"runas");
    else if (command == L"--desktop-menu" && count > 3)
        DesktopMenu({_wtoi(arguments[2]), _wtoi(arguments[3])}).show();
    else if (command == L"--run")
        showRunDialog();
    else if (command == L"--power" && count > 2)
        changePower(arguments[2]);
    else if (command == L"--status")
        sendSystemStatus();
    else if (command == L"--eject" && count > 3)
        showEjectMenu({_wtoi(arguments[2]), _wtoi(arguments[3])});
    else if (command == L"--sound")
        playDefaultSound();
    else if (command == L"--change-server" && count > 2)
        publishChangeServer(reinterpret_cast<HWND>(static_cast<UINT_PTR>(_wcstoui64(arguments[2], nullptr, 10))));
    else if (command == L"--startup")
        runStartupPrograms();
    else if (command == L"--store")
        hostStoreApps();
    else if (command == L"--desktop")
        runDesktop();
    else if (command == L"--backdrop")
        saveBackdrops();
    else
        return false;
    return true;
}
