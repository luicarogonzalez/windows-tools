// The Windows key combinations that Explorer normally handles.
#pragma once
#include "common.h"

enum Shortcut : int { FilesShortcut = 1, RunShortcut, SettingsShortcut, SystemMenuShortcut, DesktopShortcut, MinimizeShortcut, RestoreShortcut,
                      ProjectShortcut, SnapLeftShortcut, SnapRightShortcut, SnapUpShortcut, SnapDownShortcut, MoveLeftShortcut,
                      MoveRightShortcut, FirstAppShortcut = 100 }; // from here on, one per program: Win+1, Win+2…

/// Registers them in the name of the window, which will receive WM_HOTKEY with the Shortcut. Returns how many it got. Only
/// makes sense without Explorer: if they were taken from it, it could not get them back when it restarts.
int registerShortcuts(HWND window);

/// Recognizes the Windows key pressed and released on its own, with no other key in between.
class StartKey
{
public:
    /// Returns whether that just happened. wasDown: the key was already down, so it is only repeating.
    bool next(DWORD key, bool isDown, bool wasDown);

private:
    bool alone_ = false;
};

/// From here on that window gets HSHELL_TASKMAN whenever the Windows key is pressed on its own. Windows only sends it to whoever
/// called SetShellWindow, a role the bar cannot keep: Store apps need it, and if its owner crashes Windows opens Explorer.
void watchStartKey(HWND notified);
