// The service that reads the CPU temperature. It needs administrator rights and the PawnIO driver, so it lives in a
// separate process that does nothing else. It starts when the app needs the reading and closes by itself when the app stops asking.
// Without PawnIO installed, the CPU temperature shows as "–" and everything else works the same.
#pragma once
#include "common.h"

constexpr wchar_t ServiceName[] = L"FlowrateTemperature";

int runService();

/// Reads once and writes the result to a file, to check from the installer that the sensor responds.
int testTemperature(const std::wstring& output);

/// The app's side: requests the reading and receives the latest.
class CpuTemperature
{
public:
    double read(); // °C, or NaN if there is none yet
    void release();

private:
    struct Unmap { void operator()(const void* view) const { UnmapViewOfFile(view); } };
    bool connect();

    Handle request_, section_;
    std::unique_ptr<const void, Unmap> view_;
    ULONGLONG nextTry_ = 0;
};
