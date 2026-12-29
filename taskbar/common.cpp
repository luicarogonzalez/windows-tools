#include "common.h"

#include <userenv.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "userenv.lib")

bool sameText(const std::wstring& a, const std::wstring& b)
{
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool endsWith(const std::wstring& text, const std::wstring& ending)
{
    return text.size() >= ending.size() && sameText(text.substr(text.size() - ending.size()), ending);
}

std::wstring windowClass(HWND window)
{
    wchar_t name[256];
    return std::wstring(name, GetClassNameW(window, name, ARRAYSIZE(name)));
}

std::wstring desktopName()
{
    wchar_t name[128] = L"";
    GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name, sizeof name, nullptr);
    return name;
}

DWORD readNumber(const wchar_t* key, const wchar_t* name, DWORD fallback)
{
    DWORD value, size = sizeof value;
    bool found = RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS;
    return found ? value : fallback;
}

std::vector<BYTE> readBinary(const wchar_t* key, const wchar_t* name, HKEY root)
{
    DWORD size = 0;
    if (RegGetValueW(root, key, name, RRF_RT_REG_BINARY, nullptr, nullptr, &size) != ERROR_SUCCESS)
        return {};
    std::vector<BYTE> value(size);
    if (RegGetValueW(root, key, name, RRF_RT_REG_BINARY, nullptr, value.data(), &size) != ERROR_SUCCESS)
        return {};
    value.resize(size);
    return value;
}

std::optional<std::vector<std::wstring>> readList(const wchar_t* key, const wchar_t* name)
{
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS)
        return std::nullopt;
    std::vector<wchar_t> text(size / sizeof(wchar_t) + 2);
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_MULTI_SZ, nullptr, text.data(), &size) != ERROR_SUCCESS)
        return std::nullopt;
    std::vector<std::wstring> values;
    for (const wchar_t* next = text.data(); *next; next += values.back().size() + 1)
        values.emplace_back(next);
    return values;
}

void writeList(const wchar_t* key, const wchar_t* name, const std::vector<std::wstring>& values)
{
    std::wstring text;
    for (const std::wstring& value : values)
        text.append(value).push_back(L'\0');
    text.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_MULTI_SZ, text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)));
}

void pressKeys(std::initializer_list<WORD> keys)
{
    std::vector<INPUT> inputs;
    auto add = [&](WORD key, DWORD flags) {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = key;
        input.ki.dwFlags = flags;
        inputs.push_back(input);
    };
    for (WORD key : keys)
        add(key, 0);
    for (auto key = keys.end(); key != keys.begin();)
        add(*--key, KEYEVENTF_KEYUP);
    SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

void startHelper(const std::wstring& arguments, HANDLE* process)
{
    if (process)
        *process = nullptr;
    wchar_t program[MAX_PATH];
    GetModuleFileNameW(nullptr, program, ARRAYSIZE(program));
    std::wstring command = L"\"" + std::wstring(program) + L"\" " + arguments;

    // Freshly read environment variables: programs opened from here do not inherit the ones the bar had when it started.
    HANDLE token = nullptr;
    void* environment = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_DUPLICATE, &token))
    {
        CreateEnvironmentBlock(&environment, token, FALSE);
        CloseHandle(token);
    }

    STARTUPINFOW startup{sizeof startup};
    startup.dwFlags = STARTF_FORCEOFFFEEDBACK;
    PROCESS_INFORMATION started;
    if (CreateProcessW(program, command.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
                       environment, nullptr, &startup, &started))
    {
        AllowSetForegroundWindow(started.dwProcessId); // so that whatever it opens ends up in front
        ResumeThread(started.hThread);
        CloseHandle(started.hThread);
        if (process)
            *process = started.hProcess;
        else
            CloseHandle(started.hProcess);
    }
    if (environment)
        DestroyEnvironmentBlock(environment);
}

UINT backdropReadyMessage()
{
    static const UINT message = RegisterWindowMessageW(L"TaskbarBackdropReady");
    return message;
}

UINT takeRoleMessage()
{
    static const UINT message = RegisterWindowMessageW(L"TaskbarTakeDesktopRole");
    return message;
}

void useDarkMenus(bool dark)
{
    // Windows does not document this function: it is the one Explorer itself uses for its dark menus.
    constexpr int SetPreferredAppMode = 135, ForceDark = 2, ForceLight = 3;
    if (HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        if (auto setMode = reinterpret_cast<int(WINAPI*)(int)>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(SetPreferredAppMode))))
            setMode(dark ? ForceDark : ForceLight);
}
