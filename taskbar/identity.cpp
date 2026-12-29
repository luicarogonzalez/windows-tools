#include "identity.h"

#include <appmodel.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <propkey.h> // after shobjidl.h, which it depends on
#include <propvarutil.h>
#include <wrl/client.h>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "propsys.lib")
#pragma comment(lib, "shell32.lib")

using Microsoft::WRL::ComPtr;

bool Identity::matches(const Identity& other) const
{
    if (!id.empty() && !other.id.empty())
        return sameText(id, other.id);
    return !path.empty() && sameText(path, other.path);
}

bool belongsOnBar(HWND window)
{
    if (!IsWindowVisible(window))
        return false;
    DWORD cloaked = 0; // those on other virtual desktops, and suspended apps
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked || GetPropW(window, L"ITaskList_Deleted")) // the program asked for it not to appear
        return false;
    if (windowClass(window) == L"Windows.UI.Core.CoreWindow") // Start, volume, notifications… Apps go inside a frame
        return false;
    const LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (style & WS_EX_APPWINDOW)
        return true;
    return !(style & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) && !GetWindow(window, GW_OWNER);
}

Identity identify(HWND window)
{
    Identity result;
    ComPtr<IPropertyStore> store;
    PROPVARIANT value;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&store))) && SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &value)))
    {
        if (value.vt == VT_LPWSTR)
            result.id = value.pwszVal;
        PropVariantClear(&value);
    }
    if (windowClass(window) == L"ApplicationFrameWindow")
        return result; // the frame of Store apps: its process is the same for all of them

    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId))
    {
        wchar_t text[1024];
        DWORD length = ARRAYSIZE(text);
        if (QueryFullProcessImageNameW(process, 0, text, &length))
            result.path = text;
        UINT32 idLength = ARRAYSIZE(text);
        if (result.id.empty() && GetApplicationUserModelId(process, &idLength, text) == ERROR_SUCCESS)
            result.id = text;
        CloseHandle(process);
    }
    return result;
}

std::wstring windowTitle(HWND window)
{
    wchar_t text[512];
    return std::wstring(text, GetWindowTextW(window, text, ARRAYSIZE(text)));
}

HWND explorerBar()
{
    // Ours has another one with the same name, to receive the icons. Helpers have to skip it too, even though
    // they are another process.
    DWORD own = 0;
    GetWindowThreadProcessId(FindWindowW(ControlClass, nullptr), &own);
    for (HWND bar = nullptr; (bar = FindWindowExW(nullptr, bar, L"Shell_TrayWnd", nullptr)) != nullptr;)
    {
        DWORD process = 0;
        GetWindowThreadProcessId(bar, &process);
        if (process != GetCurrentProcessId() && process != own)
            return bar;
    }
    return nullptr;
}
