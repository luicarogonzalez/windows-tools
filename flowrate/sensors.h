// Readings from the computer that do not depend on the Kraken. Only queries what it is asked for.
#pragma once
#include "metrics.h"
#include "service.h"

#include <winternl.h>
#include <d3dkmthk.h>

struct DriveUse
{
    std::wstring name;
    double used, total;
};
std::vector<DriveUse> readDrives();

/// Name and value pairs with the computer's components.
std::vector<std::pair<std::wstring, std::wstring>> readSpecs();

class Sensors
{
public:
    Sensors();
    ~Sensors();
    void read(MetricSet wanted, Readings& readings);

private:
    void readCpuLoad(Readings& readings);
    void readCpuClock(Readings& readings);
    void readGpu(Readings& readings);
    void readGpuLoad(Readings& readings);
    void readNetwork(Readings& readings);
    void openGpuLoad();
    void closeGpuLoad();

    CpuTemperature cpuTemperature_;
    double baseClock_ = 0;

    struct CoreTimes { LONGLONG idle, total; };
    std::array<CoreTimes, MaxCores> coreTimes_{};

    HANDLE clockQuery_ = nullptr;
    ULONGLONG clockValue_ = 0;
    DWORD clockBase_ = 0;

    D3DKMT_HANDLE gpu_ = 0;
    LUID gpuId_{};
    ULONG gpuSegments_ = 0;

    HMODULE nvapi_ = nullptr;
    void* nvidiaGpu_ = nullptr;
    int(__cdecl* nvidiaLoad_)(void*, void*) = nullptr;
    void* (__cdecl* nvidiaFunction_)(unsigned) = nullptr;
    bool nvidiaFailed_ = false;

    ULONGLONG networkTick_ = 0, received_ = 0, sent_ = 0;
};
