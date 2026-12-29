// Interface colors, following Windows' light or dark mode.
#pragma once
#include "common.h"

struct Theme
{
    bool dark;
    COLORREF window, side, panel, control, hover, line, text, dim;
    COLORREF accent, accentText; // also the color of the charts
    COLORREF warm;               // second color of the charts, and warnings
};
Theme currentTheme();

/// Makes the menus and the title bar dark or light. It must be called before showing the first menu.
void themeMenus(bool dark);
void themeTitleBar(HWND window, bool dark);
