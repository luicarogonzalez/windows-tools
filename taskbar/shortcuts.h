// The Windows key combinations that Explorer normally handles.
#pragma once
#include "common.h"

enum Shortcut : int { FilesShortcut = 1, RunShortcut, SettingsShortcut, SystemMenuShortcut, DesktopShortcut, MinimizeShortcut, RestoreShortcut,
                      ProjectShortcut, SnapLeftShortcut, SnapRightShortcut, SnapUpShortcut, SnapDownShortcut, MoveLeftShortcut,
                      MoveRightShortcut, FirstAppShortcut = 100 }; // from here on, one per program: Win+1, Win+2…

/// Registers them in the name of the window, which will receive WM_HOTKEY with the Shortcut. Returns how many it got. Only
/// makes sense without Explorer: if they were taken from it, it could not get them back when it restarts.
int registerShortcuts(HWND window);
