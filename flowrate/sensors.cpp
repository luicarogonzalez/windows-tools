#include "sensors.h"

#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <perflib.h>

#include <algorithm>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ntdll.lib")

namespace
{
std::wstring readText(const wchar_t* key, const wchar_t* name)
{
    wchar_t text[256];
    DWORD size = sizeof text;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, nullptr, text, &size) != ERROR_SUCCESS) return {};
    std::wstring value = text;
    while (!value.empty() && value.back() == L' ') value.pop_back();
    return value;
}

DWORD readNumber(const wchar_t* key, const wchar_t* name)
{
    DWORD value = 0, size = sizeof value;
    RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value;
}

template <class T> bool queryGpu(D3DKMT_HANDLE gpu, KMTQUERYADAPTERINFOTYPE type, T& data)
{
    D3DKMT_QUERYADAPTERINFO query{gpu, type, &data, sizeof data};
    return D3DKMTQueryAdapterInfo(&query) >= 0;
}

constexpr wchar_t CpuKey[] = L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";
constexpr wchar_t BoardKey[] = L"HARDWARE\\DESCRIPTION\\System\\BIOS";
constexpr wchar_t WindowsKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
} // namespace

Sensors::Sensors() : baseClock_(readNumber(CpuKey, L"~MHz"))
{
    // The real GPU is the one that reports its temperature; virtual adapters do not.
    D3DKMT_ENUMADAPTERS2 list{};
    if (D3DKMTEnumAdapters2(&list) < 0) return;
    std::vector<D3DKMT_ADAPTERINFO> adapters(list.NumAdapters);
    list.pAdapters = adapters.data();
    if (D3DKMTEnumAdapters2(&list) < 0) return;
    adapters.resize(list.NumAdapters);
    for (const auto& adapter : adapters)
    {
        D3DKMT_ADAPTER_PERFDATA data{};
        if (!gpu_ && queryGpu(adapter.hAdapter, KMTQAITYPE_ADAPTERPERFDATA, data) && data.Temperature)
        {
            gpu_ = adapter.hAdapter;
            gpuId_ = adapter.AdapterLuid;
            D3DKMT_QUERYSTATISTICS query{};
            query.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
            query.AdapterLuid = gpuId_;
            if (D3DKMTQueryStatistics(&query) >= 0) gpuSegments_ = query.QueryResult.AdapterInformation.NbSegments;
            continue;
        }
        const D3DKMT_CLOSEADAPTER unused{adapter.hAdapter};
        D3DKMTCloseAdapter(&unused);
    }
}

Sensors::~Sensors()
{
    closeGpuLoad();
    if (clockQuery_) PerfCloseQueryHandle(clockQuery_);
    if (gpu_)
    {
        const D3DKMT_CLOSEADAPTER adapter{gpu_};
        D3DKMTCloseAdapter(&adapter);
    }
}

void Sensors::read(MetricSet wanted, Readings& readings)
{
    if (wanted & bit(Metric::CpuTemp)) readings[Metric::CpuTemp] = cpuTemperature_.read();
    else cpuTemperature_.release();
    if (wanted & bit(Metric::CpuLoad)) readCpuLoad(readings);
    if (wanted & bit(Metric::CpuClock)) readCpuClock(readings);
    if (wanted & (bit(Metric::GpuTemp) | bit(Metric::GpuClock) | bit(Metric::GpuFan) | bit(Metric::GpuPower))) readGpu(readings);
    if (wanted & bit(Metric::GpuLoad)) readGpuLoad(readings);
    else closeGpuLoad();
    if (wanted & (bit(Metric::Download) | bit(Metric::Upload))) readNetwork(readings);
    else networkTick_ = 0;
    if (wanted & bit(Metric::MemoryLoad))
    {
        MEMORYSTATUSEX memory{sizeof memory};
        GlobalMemoryStatusEx(&memory);
        readings.memoryTotal = static_cast<double>(memory.ullTotalPhys);
        readings.memoryUsed = static_cast<double>(memory.ullTotalPhys - memory.ullAvailPhys);
        readings[Metric::MemoryLoad] = readings.memoryUsed / readings.memoryTotal * 100;
    }
}

void Sensors::readCpuLoad(Readings& readings)
{
    SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION cores[MaxCores];
    ULONG size = 0;
    if (NtQuerySystemInformation(SystemProcessorPerformanceInformation, cores, sizeof cores, &size) < 0) return;
    readings.coreCount = static_cast<int>(size / sizeof cores[0]);
    LONGLONG idleSum = 0, totalSum = 0;
    for (int i = 0; i < readings.coreCount; i++)
    {
        const CoreTimes now{cores[i].IdleTime.QuadPart, cores[i].KernelTime.QuadPart + cores[i].UserTime.QuadPart}; // kernel time already includes idle time
        const LONGLONG idle = now.idle - coreTimes_[i].idle, total = now.total - coreTimes_[i].total;
        if (coreTimes_[i].total && total > 0) readings.cores[i] = std::clamp(100.f * (total - idle) / total, 0.f, 100.f);
        if (coreTimes_[i].total) idleSum += idle, totalSum += total;
        coreTimes_[i] = now;
    }
    if (totalSum > 0) readings[Metric::CpuLoad] = std::clamp(100.0 * (totalSum - idleSum) / totalSum, 0.0, 100.0);
}

void Sensors::readCpuClock(Readings& readings)
{
    // "% Processor Performance": how fast it runs relative to its base frequency. It is an average, so it is
    // computed from the difference between two readings of an accumulator and its base.
    constexpr GUID ProcessorInformation{0xb4fc721a, 0x0378, 0x476f, {0x89, 0xba, 0xa5, 0xa7, 0x9f, 0x81, 0x0b, 0x36}};
    constexpr ULONG Performance = 24, PerformanceBase = 25;
    if (!clockQuery_)
    {
        if (PerfOpenQueryHandle(nullptr, &clockQuery_) != ERROR_SUCCESS) return;
        for (const ULONG counter : {Performance, PerformanceBase})
        {
            struct { PERF_COUNTER_IDENTIFIER id; wchar_t instance[8]; } request{};
            request.id.CounterSetGuid = ProcessorInformation;
            request.id.Size = sizeof request;
            request.id.CounterId = counter;
            request.id.InstanceId = PERF_WILDCARD_COUNTER;
            wcscpy_s(request.instance, L"_Total");
            PerfAddCounters(clockQuery_, &request.id, sizeof request);
        }
    }
    alignas(8) BYTE data[1024];
    DWORD size = 0;
    const auto header = reinterpret_cast<PERF_DATA_HEADER*>(data);
    if (PerfQueryCounterData(clockQuery_, header, sizeof data, &size) != ERROR_SUCCESS || header->dwNumCounters != 2) return;

    ULONGLONG values[2]{};
    const BYTE* block = reinterpret_cast<const BYTE*>(header + 1);
    for (ULONGLONG& value : values)
    {
        const auto counter = reinterpret_cast<const PERF_COUNTER_HEADER*>(block);
        const BYTE* content = block + sizeof(PERF_COUNTER_HEADER);
        if (counter->dwType == PERF_MULTIPLE_INSTANCES)
        {
            content += sizeof(PERF_MULTI_INSTANCES);
            content += reinterpret_cast<const PERF_INSTANCE_HEADER*>(content)->Size;
        }
        else if (counter->dwType != PERF_SINGLE_COUNTER) return;
        const auto item = reinterpret_cast<const PERF_COUNTER_DATA*>(content);
        memcpy(&value, content + sizeof(PERF_COUNTER_DATA), std::min<size_t>(item->dwDataSize, sizeof value));
        block += counter->dwSize;
    }
    const DWORD base = static_cast<DWORD>(values[1]), passed = base - clockBase_;
    if (clockValue_ && passed) readings[Metric::CpuClock] = baseClock_ * static_cast<double>(values[0] - clockValue_) / passed / 100;
    clockValue_ = values[0];
    clockBase_ = base;
}

void Sensors::readGpu(Readings& readings)
{
    D3DKMT_ADAPTER_PERFDATA data{};
    if (!gpu_ || !queryGpu(gpu_, KMTQAITYPE_ADAPTERPERFDATA, data)) return;
    readings[Metric::GpuTemp] = data.Temperature / 10.0;
    readings[Metric::GpuFan] = data.FanRPM;
    readings[Metric::GpuPower] = data.Power / 10.0;
    D3DKMT_NODE_PERFDATA node{};
    if (queryGpu(gpu_, KMTQAITYPE_NODEPERFDATA, node)) readings[Metric::GpuClock] = static_cast<double>(node.Frequency) / 1e6;

    readings.gpuMemoryUsed = readings.gpuMemoryTotal = 0;
    for (ULONG i = 0; i < gpuSegments_; i++)
    {
        D3DKMT_QUERYSTATISTICS query{};
        query.Type = D3DKMT_QUERYSTATISTICS_SEGMENT;
        query.AdapterLuid = gpuId_;
        query.QuerySegment.SegmentId = i;
        if (D3DKMTQueryStatistics(&query) < 0) continue;
        const auto& segment = query.QueryResult.SegmentInformation;
        if (segment.Aperture) continue; // memory borrowed from the computer, not the card's
        readings.gpuMemoryUsed += static_cast<double>(segment.BytesResident);
        readings.gpuMemoryTotal += static_cast<double>(segment.CommitLimit);
    }
}

// GPU load comes from NVAPI: with hardware-accelerated scheduling on, the Windows counters stay at
// zero. It takes almost 3 MB, so it is only loaded while someone is showing that metric.
void Sensors::openGpuLoad()
{
    if (nvapi_ || nvidiaFailed_) return;
    nvapi_ = LoadLibraryExW(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (nvapi_) nvidiaFunction_ = reinterpret_cast<decltype(nvidiaFunction_)>(GetProcAddress(nvapi_, "nvapi_QueryInterface"));
    if (nvidiaFunction_)
    {
        const auto initialize = reinterpret_cast<int(__cdecl*)()>(nvidiaFunction_(0x0150E828));
        const auto list = reinterpret_cast<int(__cdecl*)(void**, unsigned*)>(nvidiaFunction_(0xE5AC921F));
        void* gpus[64]{};
        unsigned count = 0;
        if (initialize && list && initialize() == 0 && list(gpus, &count) == 0 && count)
        {
            nvidiaGpu_ = gpus[0];
            nvidiaLoad_ = reinterpret_cast<decltype(nvidiaLoad_)>(nvidiaFunction_(0x60DED2ED));
        }
    }
    if (!nvidiaLoad_)
    {
        closeGpuLoad();
        nvidiaFailed_ = true;
    }
}

void Sensors::closeGpuLoad()
{
    if (!nvapi_) return;
    if (nvidiaFunction_)
        if (const auto unload = reinterpret_cast<int(__cdecl*)()>(nvidiaFunction_(0xD22BDD7E))) unload();
    FreeLibrary(nvapi_);
    nvapi_ = nullptr;
    nvidiaFunction_ = nullptr;
    nvidiaLoad_ = nullptr;
    nvidiaGpu_ = nullptr;
}

void Sensors::readGpuLoad(Readings& readings)
{
    openGpuLoad();
    if (!nvidiaLoad_) return;
    struct { unsigned version, flags; struct { unsigned present, percent; } engines[8]; } data{};
    data.version = sizeof data | 1 << 16;
    if (nvidiaLoad_(nvidiaGpu_, &data) == 0 && data.engines[0].present) readings[Metric::GpuLoad] = data.engines[0].percent;
}

void Sensors::readNetwork(Readings& readings)
{
    MIB_IF_TABLE2* table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR) return;
    ULONGLONG received = 0, sent = 0;
    for (ULONG i = 0; i < table->NumEntries; i++)
    {
        const MIB_IF_ROW2& row = table->Table[i];
        if (!row.InterfaceAndOperStatusFlags.HardwareInterface || row.OperStatus != IfOperStatusUp) continue;
        received += row.InOctets;
        sent += row.OutOctets;
    }
    FreeMibTable(table);
    const ULONGLONG now = GetTickCount64();
    if (networkTick_ && now > networkTick_ && received >= received_ && sent >= sent_)
    {
        const double seconds = (now - networkTick_) / 1000.0;
        readings[Metric::Download] = (received - received_) / seconds;
        readings[Metric::Upload] = (sent - sent_) / seconds;
    }
    networkTick_ = now;
    received_ = received;
    sent_ = sent;
}

std::vector<DriveUse> readDrives()
{
    std::vector<DriveUse> drives;
    const DWORD present = GetLogicalDrives();
    for (int i = 0; i < 26; i++)
    {
        const wchar_t root[] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', 0};
        ULARGE_INTEGER free{}, total{};
        if (!(present >> i & 1) || GetDriveTypeW(root) != DRIVE_FIXED || !GetDiskFreeSpaceExW(root, nullptr, &total, &free)) continue;
        drives.push_back({std::wstring(root, 2), static_cast<double>(total.QuadPart - free.QuadPart), static_cast<double>(total.QuadPart)});
    }
    return drives;
}

std::vector<std::pair<std::wstring, std::wstring>> readSpecs()
{
    std::vector<std::pair<std::wstring, std::wstring>> specs;
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    specs.emplace_back(L"Processor", readText(CpuKey, L"ProcessorNameString") + format(L" · %lu threads", system.dwNumberOfProcessors));
    specs.emplace_back(L"Motherboard", readText(BoardKey, L"BaseBoardManufacturer") + L" " + readText(BoardKey, L"BaseBoardProduct"));
    specs.emplace_back(L"BIOS", readText(BoardKey, L"BIOSVersion") + L" · " + readText(BoardKey, L"BIOSReleaseDate"));

    // Memory modules, from the SMBIOS tables the BIOS leaves (type 17).
    std::vector<BYTE> tables(GetSystemFirmwareTable('RSMB', 0, nullptr, 0));
    GetSystemFirmwareTable('RSMB', 0, tables.data(), static_cast<DWORD>(tables.size()));
    int module = 0;
    for (size_t at = 8; at + 4 < tables.size();)
    {
        const BYTE* entry = &tables[at];
        const size_t length = entry[1];
        if (length < 4 || at + length > tables.size()) break;
        const auto word = [&](size_t offset) { return offset + 2 <= length ? MAKEWORD(entry[offset], entry[offset + 1]) : WORD{0}; };
        const auto text = [&](size_t offset) -> std::wstring {
            if (offset >= length || !entry[offset]) return {};
            const char* item = reinterpret_cast<const char*>(entry + length);
            for (int i = 1; i < entry[offset] && *item; i++) item += strlen(item) + 1;
            std::wstring value(item, item + strlen(item));
            while (!value.empty() && value.back() == L' ') value.pop_back();
            return value;
        };
        if (entry[0] == 17 && word(0x0C) && word(0x0C) != 0x7FFF)
            specs.emplace_back(format(L"Memory %d", ++module), format(L"%d GB · %d MHz · ", word(0x0C) / 1024, word(0x20) ? word(0x20) : word(0x15)) +
                                                                    text(0x17) + L" " + text(0x1A));
        at += length;
        while (at + 1 < tables.size() && (tables[at] || tables[at + 1])) at++;
        at += 2;
    }

    DISPLAY_DEVICEW adapter{sizeof adapter};
    std::wstring seen;
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &adapter, 0); i++)
    {
        const std::wstring name = adapter.DeviceString;
        if (seen.find(name + L"\n") != std::wstring::npos) continue;
        seen += name + L"\n";
        specs.emplace_back(L"Graphics", name);
    }
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &adapter, 0); i++)
    {
        DEVMODEW mode{};
        mode.dmSize = sizeof mode;
        if (!(adapter.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) || !EnumDisplaySettingsW(adapter.DeviceName, ENUM_CURRENT_SETTINGS, &mode)) continue;
        specs.emplace_back(L"Monitor", format(L"%lu × %lu at %lu Hz", mode.dmPelsWidth, mode.dmPelsHeight, mode.dmDisplayFrequency));
    }
    specs.emplace_back(L"Windows", readText(WindowsKey, L"ProductName") + L" " + readText(WindowsKey, L"DisplayVersion") + L" · build " +
                                       readText(WindowsKey, L"CurrentBuild"));
    return specs;
}
