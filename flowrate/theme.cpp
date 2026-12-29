#include "theme.h"

#include <dwmapi.h>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "dwmapi.lib")

Theme currentTheme()
{
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr,
                 &light, &size);
    if (light)
        return {false, RGB(240, 244, 243), RGB(228, 235, 233), RGB(255, 255, 255), RGB(231, 237, 235), RGB(216, 226, 223), RGB(214, 222, 220),
                RGB(22, 32, 34), RGB(88, 103, 104), RGB(15, 138, 115), RGB(255, 255, 255), RGB(194, 98, 14)};
    return {true, RGB(17, 23, 25), RGB(12, 17, 19), RGB(27, 34, 36), RGB(41, 51, 54), RGB(54, 67, 70), RGB(47, 58, 61),
            RGB(233, 240, 239), RGB(150, 166, 167), RGB(47, 168, 143), RGB(6, 20, 17), RGB(217, 130, 43)};
}

void themeMenus(bool dark)
{
    // Windows 10 does not document this function, but it is the one Explorer uses.
    const HMODULE library = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) return;
    if (const auto setMode = reinterpret_cast<int(WINAPI*)(int)>(GetProcAddress(library, MAKEINTRESOURCEA(135)))) setMode(dark ? 2 : 3);
    if (const auto refresh = reinterpret_cast<void(WINAPI*)()>(GetProcAddress(library, MAKEINTRESOURCEA(136)))) refresh();
}

void themeTitleBar(HWND window, bool dark)
{
    const BOOL value = dark;
    DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &value, sizeof value);
}
