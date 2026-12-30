// Tests for what does not need a bar on screen: pinned programs, program identification and icons.
#include "arrange.h"
#include "startup.h"
#include "month.h"
#include "tasks.h"
#include "store.h"
#include "shortcuts.h"
#include "watchdog.h"

#include <shlobj.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace
{
int failures = 0;

void check(bool passed, const char* what)
{
    if (passed)
        return;
    failures++;
    std::printf("FAILED: %s\n", what);
}

void append(std::vector<BYTE>& blob, const wchar_t* location)
{
    PIDLIST_ABSOLUTE id = nullptr;
    if (FAILED(SHParseDisplayName(location, nullptr, &id, 0, nullptr)))
        return;
    const DWORD length = ILGetSize(id);
    blob.push_back(0);
    blob.insert(blob.end(), reinterpret_cast<const BYTE*>(&length), reinterpret_cast<const BYTE*>(&length + 1));
    blob.insert(blob.end(), reinterpret_cast<const BYTE*>(id), reinterpret_cast<const BYTE*>(id) + length);
    CoTaskMemFree(id);
}

void taskband()
{
    wchar_t windows[MAX_PATH];
    GetWindowsDirectoryW(windows, MAX_PATH);
    const std::wstring notepad = std::wstring(windows) + L"\\notepad.exe";
    const std::wstring settings = L"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel";

    std::vector<BYTE> blob;
    append(blob, notepad.c_str());
    append(blob, settings.c_str());
    blob.push_back(0xFF);
    const std::vector<std::wstring> pins = parseTaskband(blob);
    check(pins.size() == 2, "both pinned programs are read");
    check(pins.size() == 2 && sameText(pins[0], notepad), "a pinned file");
    check(pins.size() == 2 && sameText(pins[1], settings), "a pinned Store app");

    check(parseTaskband({}).empty(), "nothing pinned");
    check(parseTaskband({0xFF}).empty(), "empty list");
    blob.resize(20);
    check(parseTaskband(blob).empty(), "truncated data");
}

void identities()
{
    const Identity chrome{L"Chrome", L"C:\\chrome.exe"}, webApp{L"Chrome._crx_abc", L"C:\\chrome.exe"}, plain{L"", L"c:\\CHROME.exe"};
    check(chrome.matches({L"chrome", L"D:\\other.exe"}), "the identifier decides");
    check(!chrome.matches(webApp), "a Chrome web app is separate");
    check(chrome.matches(plain), "without an identifier the executable decides");
    check(!Identity{}.matches(Identity{}), "two unknowns are not the same one");
    check(Identity{L"Microsoft.WindowsNotepad_8wekyb3d8bbwe!App", L""}.isStoreApp() && !chrome.isStoreApp(), "Store app");
}

void windowOrder()
{
    const auto window = [](INT_PTR number) { return reinterpret_cast<HWND>(number); };
    const std::vector<HWND> windows{window(10), window(20), window(30)};
    check(windowAfter(window(10), windows) == window(20), "the next window");
    check(windowAfter(window(30), windows) == window(10), "the first comes after the last");
    check(windowAfter(window(10), {window(10)}) == window(10), "with a single window, itself");
    check(!windowAfter(window(40), windows) && !windowAfter(nullptr, windows), "the active one belongs to another program");
}

void storeApps()
{
    check(opensStoreApp(L"shell:AppsFolder\\Microsoft.MicrosoftStickyNotes_8wekyb3d8bbwe!App"), "a Store app");
    check(!opensStoreApp(L"shell:AppsFolder\\Chrome"), "an ordinary program from the application list");
    check(opensStoreApp(L"ms-settings:") && opensStoreApp(L"ms-settings:sound"), "Settings is a Store app");
    check(!opensStoreApp(L"taskmgr.exe") && !opensStoreApp(L"C:\\Windows\\notepad.exe") && !opensStoreApp(L"C:\\Windows"), "programs and folders");
    check(!opensStoreApp(L"shell:::{52205FD8-5DFB-447D-801A-D0B52F2E83E1}"), "a Windows location");
    check(needsStoreHost(L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel"), "Settings needs the host");
    check(needsStoreHost(L"Does.NotExist_cw5n1h2txyewy!App"), "when in doubt, the host is started");
}

void startKey()
{
    StartKey keys;
    const auto down = [&](DWORD key, bool wasDown = false) { return keys.next(key, true, wasDown); };
    const auto up = [&](DWORD key) { return keys.next(key, false, true); };
    check(!down(VK_LWIN) && !down(VK_LWIN, true) && up(VK_LWIN), "the Windows key on its own");
    check(!down(VK_LWIN) && !down('E') && !up('E') && !up(VK_LWIN), "a combination with the Windows key");
    check(!down(VK_LWIN) && !down('E') && !up('E') && !down(VK_LWIN, true) && !up(VK_LWIN), "still a combination if it goes on repeating");
    check(!down('A') && !up('A') && !down(VK_RWIN) && up(VK_RWIN), "on its own again, after typing");
    check(!up(VK_LWIN), "released without having seen it pressed");
    check(!down(VK_LWIN) && !down('L') && !down(VK_LWIN) && up(VK_LWIN), "on its own after locking, which hides the releases");
}

void images()
{
    const Image red{4, std::vector<uint32_t>(16, 0xFFFF0000)}, blue{4, std::vector<uint32_t>(16, 0xFF0000FF)};
    check(resize(red, 3).pixels == std::vector<uint32_t>(9, 0xFFFF0000), "shrinking preserves a solid color");
    check(resize(red, 7).pixels == std::vector<uint32_t>(49, 0xFFFF0000), "enlarging preserves a solid color");
    check(looksLike(red, red) && !looksLike(red, blue) && !looksLike(red, resize(red, 3)), "image comparison");

    Image half{2, {0xFFFFFFFF, 0, 0xFFFFFFFF, 0}};
    check(resize(half, 1).pixels[0] == 0x80808080, "shrinking averages the transparency too");
    check(mix(0x000000, RGB(255, 0, 0), 255) == 0xFF0000 && mix(0x102030, RGB(255, 0, 0), 0) == 0x102030, "color mixing");

    const Image shield = imageFromIcon(LoadIconW(nullptr, IDI_SHIELD), 24);
    check(shield.size == 24 && shield.pixels.size() == 24 * 24, "a Windows icon");
    check((shield.pixels[0] >> 24) == 0, "the corner of the icon is transparent");
    check((shield.pixels[12 * 24 + 12] >> 24) == 255, "the center of the icon is opaque");
    check(imageFromFile(L"C:\\does-not-exist.exe", 0, 24).empty(), "a file that does not exist");
}

void lists()
{
    constexpr wchar_t Key[] = L"Software\\TaskbarTests";
    const std::vector<std::wstring> values = {L"C:\\one.lnk", L"two with spaces", L"ñandú"};
    writeList(Key, L"List", values);
    check(readList(Key, L"List") == values, "the saved list comes back the same");
    writeList(Key, L"Empty", {});
    check(readList(Key, L"Empty") == std::vector<std::wstring>{}, "an empty list");
    check(!readList(Key, L"Other"), "a list that does not exist");
    RegDeleteTreeW(HKEY_CURRENT_USER, Key);
}
}

void startup()
{
    wchar_t windows[MAX_PATH];
    GetWindowsDirectoryW(windows, MAX_PATH);
    const std::wstring notepad = std::wstring(windows) + L"\\notepad.exe";
    auto splits = [](const std::wstring& command, const std::wstring& file, const std::wstring& arguments) {
        const StartupProgram program = parseCommand(L"x", command);
        return sameText(program.file, file) && program.arguments == arguments;
    };
    check(splits(L"\"" + notepad + L"\" -a \"b c\"", notepad, L"-a \"b c\""), "path with quotes and arguments");
    check(splits(L"\"" + notepad + L"\"", notepad, L""), "path with quotes and no arguments");
    check(splits(L"%windir%\\notepad.exe  /p x", notepad, L"/p x"), "environment variables");
    check(splits(L"rundll32.exe some.dll,Entry", L"rundll32.exe", L"some.dll,Entry"), "an executable without a path");
    check(splits(L"C:\\does not\\exist.exe -x", L"C:\\does", L"not\\exist.exe -x"), "if there is no such file, the first word");

    wchar_t temporary[MAX_PATH];
    GetTempPathW(MAX_PATH, temporary);
    const std::wstring folder = std::wstring(temporary) + L"taskbar test", program = folder + L"\\a program.exe";
    CreateDirectoryW(folder.c_str(), nullptr);
    CloseHandle(CreateFileW(program.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
    check(splits(program + L" --startup", program, L"--startup"), "path with spaces and no quotes");
    DeleteFileW(program.c_str());
    RemoveDirectoryW(folder.c_str());

    check(isStartupApproved({}) && isStartupApproved({2, 0, 0, 0}) && isStartupApproved({6, 0}), "enabled programs");
    check(!isStartupApproved({3, 0, 0, 0}) && !isStartupApproved({7}), "disabled programs");

    constexpr DWORD NoSession = 987654; // one that does not exist, to leave the marks of the real one alone
    const std::wstring marks = startupSessionKey(NoSession);
    auto isMarked = [&](const wchar_t* name) {
        HKEY opened;
        const bool exists = RegOpenKeyExW(HKEY_CURRENT_USER, (marks + L"\\" + name).c_str(), 0, KEY_READ, &opened) == ERROR_SUCCESS;
        if (exists)
            RegCloseKey(opened);
        return exists;
    };
    RegDeleteTreeW(HKEY_CURRENT_USER, marks.c_str());
    check(claimStartup(NoSession) && !claimStartup(NoSession), "startup programs are opened only once");
    check(isMarked(L"StartupHasBeenRun") && isMarked(L"RunStuffHasBeenRun"), "neither Explorer nor the host for Store apps repeats them");
    RegDeleteTreeW(HKEY_CURRENT_USER, marks.c_str());
}

void calendar()
{
    // December 2026 starts on a Tuesday.
    const auto fromSunday = monthDays(2026, 12, 0), fromMonday = monthDays(2026, 12, 1);
    check(fromSunday[0] == CalendarDay{2026, 11, 29} && fromSunday[2] == CalendarDay{2026, 12, 1}, "week starting on Sunday");
    check(fromMonday[0] == CalendarDay{2026, 11, 30} && fromMonday[1] == CalendarDay{2026, 12, 1}, "week starting on Monday");
    check(fromSunday[41] == CalendarDay{2027, 1, 9}, "the last days belong to the next year");
    check(monthDays(2026, 2, 0)[0] == CalendarDay{2026, 2, 1}, "a month that starts right on the first day of the week");
    const auto leap = monthDays(2028, 2, 0);
    check(std::count_if(leap.begin(), leap.end(), [](const CalendarDay& day) { return day.month == 2; }) == 29, "leap year");
}

void arranging()
{
    using enum Place;
    const RECT work{1920, 0, 3840, 1040};
    for (Place place : {Left, Right, TopLeft, TopRight, BottomLeft, BottomRight})
        check(placeOf(placeArea(place, work), work) == place, "each place is recognized by its area");
    const RECT left = placeArea(Left, work), corner = placeArea(BottomRight, work);
    check(left.left == 1920 && left.right == 2880 && left.bottom == 1040, "left half");
    check(corner.left == 2880 && corner.top == 520 && corner.right == 3840 && corner.bottom == 1040, "bottom right quarter");
    check(placeOf({2000, 100, 2500, 600}, work) == Free, "any other place");
    check(nextPlace(Free, Direction::Left) == Move{Left, 0} && nextPlace(Left, Direction::Right) == Move{Free, 0}, "snap and go back");
    check(nextPlace(Left, Direction::Left) == Move{Right, -1} && nextPlace(Right, Direction::Right) == Move{Left, 1}, "move to the other monitor");
    check(nextPlace(Left, Direction::Up) == Move{TopLeft, 0} && nextPlace(TopLeft, Direction::Down) == Move{Left, 0}, "quarters");
    check(nextPlace(Free, Direction::Up) == Move{Maximized, 0} && nextPlace(Maximized, Direction::Down) == Move{Free, 0}, "maximize and go back");
}

void patience()
{
    Patience spaced, close;
    check(!spaced.runsOut(0) && !spaced.runsOut(40'000) && !spaced.runsOut(80'000) && !spaced.runsOut(120'000), "isolated crashes");
    check(!close.runsOut(200'000) && !close.runsOut(205'000) && close.runsOut(210'000), "three crashes in a row");
}

int wmain(int count, wchar_t** arguments)
{
    if (count > 1 && std::wstring(arguments[1]) == L"--startup") // shows what the bar would open at sign-in, without opening it
    {
        for (const StartupProgram& program : startupPrograms())
            std::printf("%ls | %ls | %ls\n", program.name.c_str(), program.file.c_str(), program.arguments.c_str());
        return 0;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 1;
    taskband();
    identities();
    windowOrder();
    storeApps();
    startKey();
    images();
    lists();
    startup();
    calendar();
    arranging();
    patience();
    std::printf(failures ? "%d tests failed\n" : "All tests passed\n", failures);
    return failures ? 1 : 0;
}
