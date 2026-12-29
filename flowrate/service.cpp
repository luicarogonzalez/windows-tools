#include "service.h"

#include <sddl.h>

#include <limits>
#include <optional>

#pragma comment(lib, "advapi32.lib")

namespace
{
constexpr wchar_t SectionName[] = L"Global\\FlowrateTemperatureData";
constexpr wchar_t RequestName[] = L"Global\\FlowrateTemperatureRequest";
constexpr DWORD IdleTimeout = 60'000; // with no requests for this long, the service closes
constexpr ULONGLONG FreshFor = 10'000;

struct SharedReading
{
    volatile LONG64 tick; // GetTickCount64 of the reading; 0 = none
    volatile LONG tenths; // tenths of °C
};

/// Reads the Ryzen's own temperature with PawnIO, a signed driver that only runs signed modules. The ACPI route
/// of the ASUS X570-F board (BREC method) does not work: the call stays waiting forever inside the firmware.
class ChipSensor
{
public:
    ChipSensor()
    {
        const std::wstring program = programPath();
        const std::vector<BYTE> module = readFile(program.substr(0, program.find_last_of(L'\\') + 1) + L"AMDFamily17.bin");
        device_ = own(CreateFileW(L"\\\\?\\GLOBALROOT\\Device\\PawnIO", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                  OPEN_EXISTING, 0, nullptr));
        error_ = device_ ? 0 : GetLastError();
        DWORD size = 0;
        if (device_ && (module.empty() || !DeviceIoControl(device_.get(), LoadModule, const_cast<BYTE*>(module.data()), static_cast<DWORD>(module.size()),
                                                           nullptr, 0, &size, nullptr)))
        {
            error_ = module.empty() ? ERROR_FILE_NOT_FOUND : GetLastError();
            device_.reset();
        }
        // Monitoring programs take turns with this lock so as not to mix up their requests to the processor.
        lock_ = own(CreateMutexW(nullptr, FALSE, L"Global\\Access_PCI"));
    }

    /// Tenths of °C.
    std::optional<int> read()
    {
        if (!device_) return {};
        constexpr ULONG64 TemperatureRegister = 0x00059800;
        struct { char name[32]; ULONG64 address; } request{"ioctl_read_smn", TemperatureRegister};
        ULONG64 value = 0;
        DWORD size = 0;
        if (lock_ && WaitForSingleObject(lock_.get(), 200) == WAIT_TIMEOUT) return {};
        const BOOL done = DeviceIoControl(device_.get(), Execute, &request, sizeof request, &value, sizeof value, &size, nullptr);
        error_ = done ? 0 : GetLastError();
        if (lock_) ReleaseMutex(lock_.get());
        if (!done || size != sizeof value) return {};

        // Bits 21 to 31: eighths of a degree. If the extended range is on, the scale starts at -49.
        const bool extended = (value & 1 << 19) || (value >> 16 & 3) == 3;
        const int tenths = static_cast<int>((value >> 21 & 0x7FF) * 10 / 8) - (extended ? 490 : 0);
        if (tenths < 50 || tenths > 1250) return {}; // not believable
        return tenths;
    }

    DWORD error() const { return error_; }

private:
    static constexpr DWORD LoadModule = 41394u << 16 | 0x821 << 2, Execute = 41394u << 16 | 0x841 << 2;
    Handle device_, lock_;
    DWORD error_ = 0;
};

SERVICE_STATUS_HANDLE statusHandle;
HANDLE stopEvent;

void report(DWORD state)
{
    SERVICE_STATUS status{SERVICE_WIN32_OWN_PROCESS, state, state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0u};
    SetServiceStatus(statusHandle, &status);
}

DWORD WINAPI control(DWORD code, DWORD, void*, void*)
{
    if (code != SERVICE_CONTROL_STOP && code != SERVICE_CONTROL_SHUTDOWN) return code == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
    SetEvent(stopEvent);
    return NO_ERROR;
}

/// An object with its own permissions: the system controls it and the session's users only get what is listed.
struct Permissions
{
    SECURITY_ATTRIBUTES attributes{sizeof attributes};
    explicit Permissions(const wchar_t* text)
    {
        ConvertStringSecurityDescriptorToSecurityDescriptorW(text, SDDL_REVISION_1, &attributes.lpSecurityDescriptor, nullptr);
    }
    ~Permissions() { LocalFree(attributes.lpSecurityDescriptor); }
};

void serve()
{
    Permissions readOnly(L"D:P(A;;GA;;;SY)(A;;0x0004;;;IU)");    // IU: FILE_MAP_READ
    Permissions signalOnly(L"D:P(A;;GA;;;SY)(A;;0x100002;;;IU)"); // IU: wait and signal
    if (!readOnly.attributes.lpSecurityDescriptor || !signalOnly.attributes.lpSecurityDescriptor) return;
    const Handle section = own(CreateFileMappingW(INVALID_HANDLE_VALUE, &readOnly.attributes, PAGE_READWRITE, 0, sizeof(SharedReading), SectionName));
    if (!section || GetLastError() == ERROR_ALREADY_EXISTS) return;
    const Handle request = own(CreateEventW(&signalOnly.attributes, FALSE, FALSE, RequestName));
    if (!request || GetLastError() == ERROR_ALREADY_EXISTS) return;
    const auto shared = static_cast<SharedReading*>(MapViewOfFile(section.get(), FILE_MAP_WRITE, 0, 0, sizeof(SharedReading)));
    if (!shared) return;

    ChipSensor sensor;
    const HANDLE events[] = {stopEvent, request.get()};
    do
    {
        if (const auto tenths = sensor.read())
        {
            shared->tenths = *tenths;
            InterlockedExchange64(&shared->tick, static_cast<LONG64>(GetTickCount64()));
        }
    } while (WaitForMultipleObjects(2, events, FALSE, IdleTimeout) == WAIT_OBJECT_0 + 1);
    UnmapViewOfFile(shared);
}

void WINAPI serviceMain(DWORD, wchar_t**)
{
    statusHandle = RegisterServiceCtrlHandlerExW(ServiceName, control, nullptr);
    if (!statusHandle) return;
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    report(SERVICE_RUNNING);
    serve();
    report(SERVICE_STOPPED);
}
} // namespace

int runService()
{
    wchar_t name[] = L"FlowrateTemperature";
    const SERVICE_TABLE_ENTRYW table[] = {{name, serviceMain}, {}};
    return StartServiceCtrlDispatcherW(table) ? 0 : 1;
}

int testTemperature(const std::wstring& output)
{
    ChipSensor sensor;
    const auto tenths = sensor.read();
    const std::string text = tenths ? std::to_string(*tenths / 10.0) : "error " + std::to_string(sensor.error());
    writeFile(output, text.data(), text.size());
    return tenths ? 0 : 1;
}

bool CpuTemperature::connect()
{
    if (view_) return true;
    const ULONGLONG now = GetTickCount64();
    if (now < nextTry_) return false;
    nextTry_ = now + 3000;

    request_.reset(OpenEventW(EVENT_MODIFY_STATE, FALSE, RequestName));
    section_.reset(OpenFileMappingW(FILE_MAP_READ, FALSE, SectionName));
    if (request_ && section_) view_.reset(MapViewOfFile(section_.get(), FILE_MAP_READ, 0, 0, sizeof(SharedReading)));
    if (view_) return true;

    // It is not running: Windows is asked to start it, and the next attempt connects.
    if (const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT))
    {
        if (const SC_HANDLE service = OpenServiceW(manager, ServiceName, SERVICE_START))
        {
            if (StartServiceW(service, 0, nullptr)) nextTry_ = now + 500;
            CloseServiceHandle(service);
        }
        CloseServiceHandle(manager);
    }
    return false;
}

double CpuTemperature::read()
{
    constexpr double Unknown = std::numeric_limits<double>::quiet_NaN();
    if (!connect()) return Unknown;
    SetEvent(request_.get());
    const auto shared = static_cast<const SharedReading*>(view_.get());
    const ULONGLONG tick = static_cast<ULONGLONG>(shared->tick);
    if (tick && GetTickCount64() - tick < FreshFor) return shared->tenths / 10.0;
    // No new readings: the service closed or is starting. Letting go allows it to be started again.
    if (tick) release();
    return Unknown;
}

void CpuTemperature::release()
{
    view_.reset();
    section_.reset();
    request_.reset();
}
