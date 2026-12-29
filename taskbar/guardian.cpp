// Guardian.exe: what Windows opens at sign-in instead of Explorer when the bar replaces it.
//   (no arguments)  opens the bar and looks after it
//   --activate      replaces Explorer from the next sign-in, for this user only
//   --restore       goes back to Explorer
#include "watchdog.h"

namespace
{
constexpr wchar_t Title[] = L"Taskbar";
constexpr wchar_t WinlogonKey[] = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";

std::wstring expand(const wchar_t* text)
{
    wchar_t expanded[MAX_PATH];
    ExpandEnvironmentStringsW(text, expanded, ARRAYSIZE(expanded));
    return expanded;
}

GuardianPlaces windowsPlaces()
{
    wchar_t program[MAX_PATH], windows[MAX_PATH];
    GetModuleFileNameW(nullptr, program, ARRAYSIZE(program));
    GetWindowsDirectoryW(windows, ARRAYSIZE(windows));
    const std::wstring folder(program, wcsrchr(program, L'\\') + 1);
    CreateDirectoryW(expand(L"%ProgramData%\\Taskbar").c_str(), nullptr);
    return {folder + L"Taskbar.exe", std::wstring(windows) + L"\\explorer.exe", WinlogonKey, expand(L"%ProgramData%\\Taskbar\\guardian-%USERNAME%.txt")};
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int)
{
    const GuardianPlaces places = windowsPlaces();
    Guardian guardian(places);
    std::wstring command = arguments;
    command.erase(command.find_last_not_of(L' ') + 1); // depending on who opens it, it may come with a trailing space
    if (command == L"--activate")
    {
        if (!guardian.activate())
            return MessageBoxW(nullptr, L"The taskbar could not be activated.", Title, MB_ICONERROR), 1;
        if (MessageBoxW(nullptr, L"This taskbar will replace the Windows one the next time you sign in.\n\nSign out now?", Title,
                        MB_YESNO | MB_ICONQUESTION) == IDYES)
            ExitWindowsEx(EWX_LOGOFF, SHTDN_REASON_FLAG_PLANNED);
        return 0;
    }
    if (command == L"--restore")
    {
        if (!Guardian::askToReturn())
            guardian.deactivate();
        return 0;
    }

    const Guardian::Ending ending = guardian.watch(instance);
    const bool explorerReady = guardian.returnToExplorer();
    if (!explorerReady)
        MessageBoxW(nullptr, L"The Windows taskbar could not be opened.\n\nSign out with Ctrl+Alt+Del and sign back in: it has already been restored.", Title,
                    MB_ICONERROR);
    else if (ending == Guardian::Ending::Failing)
        MessageBoxW(nullptr, (L"The taskbar closed several times in a row, so the Windows one is back.\n\nDetails are in " + places.log).c_str(), Title,
                    MB_ICONWARNING);
    return 0; // any other code would make Windows open it again
}
