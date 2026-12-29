#include "common.h"

#include <algorithm>
#include <cstdarg>
#include <cwchar>
#include <cwctype>

std::wstring format(const wchar_t* pattern, ...)
{
    wchar_t text[512];
    va_list arguments;
    va_start(arguments, pattern);
    _vsnwprintf_s(text, _TRUNCATE, pattern, arguments);
    va_end(arguments);
    return text;
}

std::wstring lower(std::wstring text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return text;
}

std::wstring fileName(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring programPath()
{
    wchar_t path[MAX_PATH * 2];
    return std::wstring(path, GetModuleFileNameW(nullptr, path, ARRAYSIZE(path)));
}

std::wstring dataFolder()
{
    // The tests use another folder so they do not touch the real settings.
    wchar_t folder[MAX_PATH * 2];
    DWORD length = GetEnvironmentVariableW(L"FLOWRATE_DATA", folder, ARRAYSIZE(folder));
    std::wstring path(folder, length);
    if (path.empty())
    {
        length = GetEnvironmentVariableW(L"APPDATA", folder, ARRAYSIZE(folder));
        path = std::wstring(folder, length) + L"\\" + AppName;
    }
    CreateDirectoryW(path.c_str(), nullptr);
    return path;
}

std::wstring imagesFolder()
{
    const std::wstring path = dataFolder() + L"\\images";
    CreateDirectoryW(path.c_str(), nullptr);
    return path;
}

std::vector<BYTE> readFile(const std::wstring& path)
{
    const Handle file = own(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.get(), &size) || size.QuadPart > 64 << 20) return {};
    std::vector<BYTE> data(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (!ReadFile(file.get(), data.data(), static_cast<DWORD>(data.size()), &read, nullptr) || read != data.size()) return {};
    return data;
}

bool writeFile(const std::wstring& path, const void* data, size_t size)
{
    const std::wstring temporary = path + L".new";
    {
        const Handle file = own(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
        DWORD written = 0;
        if (!file || !WriteFile(file.get(), data, static_cast<DWORD>(size), &written, nullptr) || written != size) return false;
        FlushFileBuffers(file.get());
    }
    return MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

Handle startHelper(const std::wstring& arguments)
{
    std::wstring command = L"\"" + programPath() + L"\" " + arguments;
    STARTUPINFOW startup{sizeof startup};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) return {};
    CloseHandle(process.hThread);
    return Handle(process.hProcess);
}
