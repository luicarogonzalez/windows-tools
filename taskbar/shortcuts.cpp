#include "shortcuts.h"

#include <utility>

namespace
{
HWND startKeyWindow = nullptr;
constexpr UINT TappedMessage = WM_APP + 1;

/// It only looks for that key. The ones programs send do not count, including the combinations the bar itself sends.
LRESULT CALLBACK keyboardProc(int code, WPARAM message, LPARAM data)
{
    static StartKey startKey;
    const auto& key = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
    if (code == HC_ACTION && !(key.flags & LLKHF_INJECTED))
    {
        const bool wasDown = GetAsyncKeyState(key.vkCode) & 0x8000; // this press does not count yet
        if (startKey.next(key.vkCode, !(key.flags & LLKHF_UP), wasDown))
        {
            // A key that does not exist, before Windows sees the release: this way it does not count it as pressed alone, and
            // neither the host for Store apps nor Explorer opens its Start menu too.
            constexpr WORD Unassigned = 0xE8;
            INPUT mask[2]{};
            mask[0].type = mask[1].type = INPUT_KEYBOARD;
            mask[0].ki.wVk = mask[1].ki.wVk = Unassigned;
            mask[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(ARRAYSIZE(mask), mask, sizeof *mask);
            PostThreadMessageW(GetCurrentThreadId(), TappedMessage, key.vkCode, 0);
        }
    }
    return CallNextHookEx(nullptr, code, message, data);
}

void announceTap(DWORD key)
{
    // Not until Windows is done with the release, which it holds back until the function above returns: the bar replies by pressing
    // Win+S, and a release halfway through leaves only the S, which gets typed. If the key is down again, it is another press.
    constexpr int Attempts = 50;
    for (int i = 0; i < Attempts; i++, Sleep(1))
        if (!(GetAsyncKeyState(key) & 0x8000))
        {
            PostMessageW(startKeyWindow, RegisterWindowMessageW(L"SHELLHOOK"), HSHELL_TASKMAN, 0);
            return;
        }
}

DWORD WINAPI watchKeyboard(void*)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    if (SetWindowsHookExW(WH_KEYBOARD_LL, keyboardProc, GetModuleHandleW(nullptr), 0))
        for (MSG message; GetMessageW(&message, nullptr, 0, 0) > 0;)
            if (message.message == TappedMessage)
                announceTap(static_cast<DWORD>(message.wParam));
    return 0;
}
}

bool StartKey::next(DWORD key, bool isDown, bool wasDown)
{
    if (key != VK_LWIN && key != VK_RWIN)
        alone_ = false;
    else if (!isDown)
        return std::exchange(alone_, false);
    else if (!wasDown)
        alone_ = true;
    return false;
}

void watchStartKey(HWND notified)
{
    // On its own thread: Windows holds back every key until this replies, and the bar is busy at times.
    constexpr SIZE_T Stack = 64 * 1024;
    startKeyWindow = notified;
    if (const HANDLE thread = CreateThread(nullptr, Stack, watchKeyboard, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr))
        CloseHandle(thread);
}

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
