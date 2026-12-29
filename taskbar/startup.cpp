#include "startup.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>

namespace
{
constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t Run32Key[] = L"Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RunOnceKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce";
constexpr wchar_t ApprovedKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\";
constexpr wchar_t SessionKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SessionInfo\\";

bool isFile(const std::wstring& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool isApproved(HKEY root, const wchar_t* list, const std::wstring& name)
{
    return isStartupApproved(readBinary((std::wstring(ApprovedKey) + list).c_str(), name.c_str(), root));
}

/// With a null approvedList the marks are not checked: that is the case of RunOnce, which has none.
void addFromKey(std::vector<StartupProgram>& programs, HKEY root, const wchar_t* key, const wchar_t* approvedList)
{
    HKEY opened;
    if (RegOpenKeyExW(root, key, 0, KEY_READ, &opened) != ERROR_SUCCESS)
        return;
    for (DWORD i = 0;; i++)
    {
        wchar_t name[512], command[2048];
        DWORD nameLength = ARRAYSIZE(name), size = sizeof command - sizeof(wchar_t), type;
        const LSTATUS status = RegEnumValueW(opened, i, name, &nameLength, nullptr, &type, reinterpret_cast<BYTE*>(command), &size);
        if (status == ERROR_NO_MORE_ITEMS)
            break;
        if (status != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
            continue;
        command[size / sizeof(wchar_t)] = L'\0';
        if (*command && (!approvedList || isApproved(root, approvedList, name)))
            programs.push_back(parseCommand(name, command));
    }
    RegCloseKey(opened);
}

void addFromFolder(std::vector<StartupProgram>& programs, const KNOWNFOLDERID& id, HKEY root)
{
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &path)))
        return;
    const std::wstring folder = std::wstring(path) + L"\\";
    CoTaskMemFree(path);
    WIN32_FIND_DATAW entry;
    const HANDLE search = FindFirstFileW((folder + L"*").c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE)
        return;
    do
        if (!(entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN)) && isApproved(root, L"StartupFolder", entry.cFileName))
            programs.push_back({entry.cFileName, folder + entry.cFileName, L""});
    while (FindNextFileW(search, &entry));
    FindClose(search);
}

/// Returns true only if the mark was not there.
bool mark(DWORD session, const wchar_t* name)
{
    DWORD outcome = 0;
    HKEY key;
    const std::wstring path = startupSessionKey(session) + L"\\" + name;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_READ, nullptr, &key, &outcome) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return outcome == REG_CREATED_NEW_KEY;
}

void launch(const StartupProgram& program)
{
    const size_t slash = program.file.find_last_of(L'\\');
    const std::wstring folder = slash == std::wstring::npos ? L"" : program.file.substr(0, slash);
    SHELLEXECUTEINFOW info{sizeof info};
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI; // a half-uninstalled program must not show an error
    info.lpFile = program.file.c_str();
    info.lpParameters = program.arguments.c_str();
    info.lpDirectory = folder.empty() ? nullptr : folder.c_str();
    info.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&info);
}
}

std::wstring startupSessionKey(DWORD session) { return SessionKey + std::to_wstring(session); }

bool claimStartup(DWORD session)
{
    // Explorer uses both marks. The host for Store apps only checks the second: if it is missing, the host opens every
    // startup program, even the disabled ones, the first time it runs.
    const bool isFirst = mark(session, L"StartupHasBeenRun");
    mark(session, L"RunStuffHasBeenRun");
    return isFirst;
}

StartupProgram parseCommand(const std::wstring& name, const std::wstring& command)
{
    wchar_t expanded[4096];
    const DWORD length = ExpandEnvironmentStringsW(command.c_str(), expanded, ARRAYSIZE(expanded));
    std::wstring text = length && length <= ARRAYSIZE(expanded) ? expanded : command;
    text.erase(0, text.find_first_not_of(L' '));

    auto split = [&](size_t fileStart, size_t fileEnd, size_t rest) -> StartupProgram {
        const size_t arguments = rest < text.size() ? text.find_first_not_of(L' ', rest) : std::wstring::npos;
        return {name, text.substr(fileStart, fileEnd - fileStart), arguments == std::wstring::npos ? L"" : text.substr(arguments)};
    };
    if (text.starts_with(L'"'))
    {
        const size_t end = std::min(text.find(L'"', 1), text.size());
        return split(1, end, end + 1);
    }
    // Without quotes, it is the shortest stretch that is a file: the same rule Windows uses.
    for (size_t end = 0; end < text.size();)
    {
        end = std::min(text.find(L' ', end + 1), text.size());
        const std::wstring candidate = text.substr(0, end);
        if (candidate.find(L'\\') != std::wstring::npos && (isFile(candidate) || isFile(candidate + L".exe")))
            return split(0, end, end);
    }
    const size_t end = std::min(text.find(L' '), text.size());
    return split(0, end, end);
}

bool isStartupApproved(const std::vector<BYTE>& mark) { return mark.empty() || !(mark[0] & 1); }

std::vector<StartupProgram> startupPrograms()
{
    std::vector<StartupProgram> programs;
    addFromKey(programs, HKEY_LOCAL_MACHINE, RunKey, L"Run");
    addFromKey(programs, HKEY_LOCAL_MACHINE, Run32Key, L"Run32");
    addFromKey(programs, HKEY_CURRENT_USER, RunKey, L"Run");
    addFromFolder(programs, FOLDERID_CommonStartup, HKEY_LOCAL_MACHINE);
    addFromFolder(programs, FOLDERID_Startup, HKEY_CURRENT_USER);
    return programs;
}

void runStartupPrograms()
{
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) || !claimStartup(session))
        return;
    std::vector<StartupProgram> programs;
    addFromKey(programs, HKEY_CURRENT_USER, RunOnceKey, nullptr);
    for (const StartupProgram& program : programs) // before opening them, so that one that fails is not repeated forever
        RegDeleteKeyValueW(HKEY_CURRENT_USER, RunOnceKey, program.name.c_str());
    for (StartupProgram& program : startupPrograms())
        programs.push_back(std::move(program));
    for (const StartupProgram& program : programs)
    {
        launch(program);
        Sleep(300); // one at a time, so they do not all compete for the disk
    }
}
