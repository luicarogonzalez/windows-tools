// What every part of the bar uses: text, registry and helper processes.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

constexpr wchar_t SettingsKey[] = L"Software\\Taskbar";
constexpr wchar_t ControlClass[] = L"TaskbarControl", DesktopClass[] = L"TaskbarDesktop";
constexpr wchar_t AppsFolder[] = L"shell:AppsFolder\\";

bool sameText(const std::wstring& a, const std::wstring& b);
bool endsWith(const std::wstring& text, const std::wstring& ending);
std::wstring windowClass(HWND window);
/// The desktop this process runs in. The one the user sees is called "Default".
std::wstring desktopName();

DWORD readNumber(const wchar_t* key, const wchar_t* name, DWORD fallback);
std::vector<BYTE> readBinary(const wchar_t* key, const wchar_t* name, HKEY root = HKEY_CURRENT_USER);
/// No value if it was never saved, which is not the same as saved empty.
std::optional<std::vector<std::wstring>> readList(const wchar_t* key, const wchar_t* name);
void writeList(const wchar_t* key, const wchar_t* name, const std::vector<std::wstring>& values);

/// Presses a key combination, for example Win+A.
void pressKeys(std::initializer_list<WORD> keys);

/// Runs this same program in another process for a one-off task (see helper.h). That way the libraries that task
/// loads, and other programs' extensions, do not keep taking up memory in the bar.
/// If process is requested, it receives the process, or null if it could not be opened; close it with CloseHandle.
void startHelper(const std::wstring& arguments, HANDLE* process = nullptr);

/// The message the helper sends once it has recomputed the backdrop.
UINT backdropReadyMessage();

/// The message that tells the bar to take the desktop role again, because another program held it for a moment.
UINT takeRoleMessage();

/// Makes this process's menus dark. Must be called before showing the first one.
void useDarkMenus(bool dark);
