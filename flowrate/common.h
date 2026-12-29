// What every part of Flowrate uses: text, folders and Windows handles.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <memory>
#include <string>
#include <vector>

constexpr wchar_t AppName[] = L"Flowrate";
constexpr wchar_t ResidentClass[] = L"FlowrateResident";

struct HandleCloser
{
    using pointer = HANDLE;
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<HANDLE, HandleCloser>;

/// Holds a newly opened handle; CreateFile's error value ends up as empty.
inline Handle own(HANDLE handle) { return Handle(handle == INVALID_HANDLE_VALUE ? nullptr : handle); }

std::wstring format(const wchar_t* pattern, ...);
std::wstring lower(std::wstring text);
std::wstring fileName(const std::wstring& path);
std::wstring programPath();

/// %APPDATA%\Flowrate and, inside it, "images". They are created if they do not exist.
std::wstring dataFolder();
std::wstring imagesFolder();

std::vector<BYTE> readFile(const std::wstring& path);

/// Writes to a separate file and swaps it in one go, so as not to leave one half written if the power goes out.
bool writeFile(const std::wstring& path, const void* data, size_t size);

/// Runs this same program in another process for a one-off task. That way the libraries that task loads do not
/// keep taking up memory in the resident program.
Handle startHelper(const std::wstring& arguments);
