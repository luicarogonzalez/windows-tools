#include "shortcuts.h"

int registerShortcuts(HWND window)
{
    struct Combination { int id; UINT modifiers, key; };
    constexpr Combination Fixed[] = {
        {FilesShortcut, 0, 'E'}, {RunShortcut, 0, 'R'}, {SettingsShortcut, 0, 'I'}, {SystemMenuShortcut, 0, 'X'},
        {DesktopShortcut, 0, 'D'}, {MinimizeShortcut, 0, 'M'}, {RestoreShortcut, MOD_SHIFT, 'M'}, {ProjectShortcut, 0, 'P'},
        {SnapLeftShortcut, 0, VK_LEFT}, {SnapRightShortcut, 0, VK_RIGHT}, {SnapUpShortcut, 0, VK_UP}, {SnapDownShortcut, 0, VK_DOWN},
        {MoveLeftShortcut, MOD_SHIFT, VK_LEFT}, {MoveRightShortcut, MOD_SHIFT, VK_RIGHT}};
    int registered = 0;
    for (const Combination& item : Fixed)
        registered += RegisterHotKey(window, item.id, MOD_WIN | MOD_NOREPEAT | item.modifiers, item.key) != 0;
    for (int i = 0; i < 10; i++) // Win+0 is the tenth
        registered += RegisterHotKey(window, FirstAppShortcut + i, MOD_WIN | MOD_NOREPEAT, '0' + (i + 1) % 10) != 0;
    return registered;
}
