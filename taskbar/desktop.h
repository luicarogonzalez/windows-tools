// The wallpaper and the desktop icons. Explorer normally provides them; without it, one of the bar's processes does.
#pragma once
#include "common.h"

/// Shows the desktop until the bar closes its window (DesktopClass).
///
/// The icons are the same folder view Explorer uses, with its menus, its dragging and its editable names.
/// It runs in a separate process because those menus load other programs' extensions, and if one fails it must not take the bar down.
void runDesktop();

/// Where --backdrop leaves the image already fitted to the monitors: BGRX, the size of all screens together.
std::wstring wallpaperFile(SIZE size);
/// The rectangle that covers every monitor.
RECT allScreens();
