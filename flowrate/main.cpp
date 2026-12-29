// Flowrate: control and monitoring of the Kraken Z and the computer. This file decides which mode the program runs in.
#include "app.h"
#include "kraken.h"
#include "prepare.h"
#include "service.h"

#include <shellapi.h>

#pragma comment(lib, "shell32.lib")

/// Writes what the Kraken reports to a file, to check the connection from the scripts.
static int writeStatus(const std::wstring& output)
{
    Kraken kraken;
    kraken.open();
    const auto status = kraken.status();
    char text[200];
    if (status)
        sprintf_s(text, "liquid=%.1f pump=%d rpm %d%% fans=%d rpm %d%% firmware=%ls lights=%d", status->liquid, status->pumpRpm, status->pumpDuty, status->fanRpm,
                  status->fanDuty, kraken.firmware().c_str(), kraken.accessories());
    else sprintf_s(text, "error %lu", kraken.openError());
    writeFile(output, text, strlen(text));
    return status ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, wchar_t*, int)
{
    int count = 0;
    wchar_t** const list = CommandLineToArgvW(GetCommandLineW(), &count);
    const std::vector<std::wstring> arguments(list, list + count);
    LocalFree(list);
    const std::wstring mode = count > 1 ? arguments[1] : L"";

    if (mode == L"--service") return runService();
    if (mode == L"--test-temperature" && count == 3) return testTemperature(arguments[2]);
    if (mode == L"--status" && count == 3) return writeStatus(arguments[2]);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (mode == L"--prepare" && count == 4) return prepareImage(arguments[3], _wtoi(arguments[2].c_str()));
    if (mode == L"--choose" && count == 3) return chooseImage(reinterpret_cast<HWND>(static_cast<ULONG_PTR>(_wcstoui64(arguments[2].c_str(), nullptr, 10))));

    // Only one copy at a time: the second one asks the first to show its window, or to close.
    const Handle single = own(CreateMutexW(nullptr, FALSE, L"FlowrateSingle"));
    const bool running = GetLastError() == ERROR_ALREADY_EXISTS;
    if (running || mode == L"--exit")
    {
        const HWND resident = FindWindowW(ResidentClass, nullptr);
        if (!resident) return running;
        if (mode == L"--exit") return !PostMessageW(resident, WM_CLOSE, 0, 0);
        if (mode != L"--hidden")
        {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(resident, WM_COMMAND, 1, 0);
        }
        return 0;
    }
    App app;
    return app.run(instance, mode == L"--hidden");
}
