#include "kraken.h"

#include <cfgmgr32.h>
#include <hidsdi.h>
#include <winusb.h>

#include <algorithm>

#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "winusb.lib")

namespace
{
constexpr GUID BulkInterface{0x30082008, 0x7ee7, 0x1125, {0x07, 0x24, 0x10, 0x15, 0x03, 0x01, 0x08, 0x19}};
constexpr DWORD ReplyTimeout = 1000;
constexpr size_t ScreenMemory = 24320; // in 1 KB blocks
constexpr BYTE AssetSlots = 16;
constexpr DWORD MaxReport = 512;

std::wstring findInterface(GUID kind)
{
    ULONG length = 0;
    if (CM_Get_Device_Interface_List_SizeW(&length, &kind, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) return {};
    std::vector<wchar_t> list(length + 1);
    if (CM_Get_Device_Interface_ListW(&kind, nullptr, list.data(), length, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) return {};
    for (const wchar_t* path = list.data(); *path; path += wcslen(path) + 1)
        if (lower(path).find(L"vid_1e71&pid_3008") != std::wstring::npos) return path;
    return {};
}

// Animation times per effect, from the slowest speed to the fastest.
constexpr WORD SpeedTable[][5] = {
    {0x32, 0x32, 0x32, 0x32, 0x32},      {0x50, 0x3C, 0x28, 0x14, 0x0A}, {0x15E, 0x12C, 0xFA, 0x96, 0x50},
    {0x640, 0x514, 0x3E8, 0x320, 0x258}, {0x320, 0x2BC, 0x1F4, 0x190, 0x12C}, {0x19, 0x14, 0x0F, 0x07, 0x04},
    {0x28, 0x1E, 0x14, 0x0A, 0x04},      {0x32, 0x28, 0x1E, 0x14, 0x0A}, {0x14, 0x14, 0x14, 0x14, 0x14},
};
} // namespace

Packet lightPacket(const Light& light)
{
    constexpr BYTE Output = 1, SyncTime = 40;
    constexpr size_t ColorStart = 7, FooterStart = ColorStart + 16 * 3;
    const LightEffect& effect = LightEffects[light.on ? std::clamp(light.effect, 0, LightEffectCount - 1) : 0];
    const WORD speed = SpeedTable[effect.speedScale][std::clamp(light.speed, 0, 4)];

    std::vector<COLORREF> colors(light.colors.begin(), light.colors.begin() + std::min<size_t>(light.colors.size(), effect.maxColors));
    if (!light.on || colors.empty()) colors.assign(1, RGB(0, 0, 0));

    Packet packet{0x2A, 0x04, Output, Output, effect.mode, LOBYTE(speed), HIBYTE(speed)};
    for (size_t i = 0; i < colors.size(); i++) // the pump expects them in green, red, blue order
    {
        packet[ColorStart + i * 3] = GetGValue(colors[i]);
        packet[ColorStart + i * 3 + 1] = GetRValue(colors[i]);
        packet[ColorStart + i * 3 + 2] = GetBValue(colors[i]);
    }
    packet[FooterStart] = static_cast<BYTE>(effect.flags + (light.backward && effect.hasDirection ? 2 : 0));
    packet[FooterStart + 1] = static_cast<BYTE>(colors.size());
    packet[FooterStart + 2] = effect.timing;
    packet[FooterStart + 3] = SyncTime;
    packet[FooterStart + 4] = effect.variant ? effect.variant : 3;
    return packet;
}

Packet speedPacket(Channel channel, const DutyTable& table)
{
    Packet packet{0x72, static_cast<BYTE>(channel)};
    std::copy(table.begin(), table.end(), packet.begin() + 4);
    return packet;
}

std::optional<KrakenStatus> parseStatus(const Packet& reply)
{
    if (reply[0] != 0x75 || (reply[15] == 0xFF && reply[16] == 0xFF)) return {}; // FF FF: sensor failure
    return KrakenStatus{reply[15] + reply[16] / 10.0, MAKEWORD(reply[17], reply[18]), reply[19], MAKEWORD(reply[23], reply[24]), reply[25]};
}

bool Kraken::open()
{
    close();
    GUID hid;
    HidD_GetHidGuid(&hid);
    const std::wstring path = findInterface(hid);
    if (path.empty())
    {
        openError_ = ERROR_FILE_NOT_FOUND;
        return false;
    }
    device_ = own(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OVERLAPPED, nullptr));
    openError_ = device_ ? 0 : GetLastError();
    if (!device_) return false;
    event_ = own(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    PHIDP_PREPARSED_DATA description = nullptr;
    HIDP_CAPS sizes{};
    if (HidD_GetPreparsedData(device_.get(), &description))
    {
        HidP_GetCaps(description, &sizes);
        HidD_FreePreparsedData(description);
    }
    writeSize_ = std::clamp<DWORD>(sizes.OutputReportByteLength, 64, MaxReport);
    readSize_ = std::clamp<DWORD>(sizes.InputReportByteLength, 64, MaxReport);

    // This has to be repeated every time the computer starts or wakes up: it turns on readings every half second.
    if (!send({0x70, 0x02, 0x01, 0xB8, 0x01}) || !send({0x70, 0x01}))
    {
        close();
        return false;
    }
    if (const auto reply = ask({0x10, 0x01})) firmware_ = format(L"%u.%u.%u", (*reply)[17], (*reply)[18], (*reply)[19]);
    if (const auto reply = ask({0x20, 0x03}))
        accessories_ = static_cast<int>(std::count_if(reply->begin() + 15, reply->begin() + 21, [](BYTE id) { return id != 0; }));
    return isOpen();
}

void Kraken::close()
{
    device_.reset();
    event_.reset();
    photosReady_ = false;
}

bool Kraken::transfer(bool write, Packet& packet, DWORD timeout)
{
    if (!device_) return false;
    OVERLAPPED operation{};
    operation.hEvent = event_.get();
    BYTE buffer[MaxReport]{};
    if (write) std::copy(packet.begin(), packet.end(), buffer);
    BOOL done = write ? WriteFile(device_.get(), buffer, writeSize_, nullptr, &operation) : ReadFile(device_.get(), buffer, readSize_, nullptr, &operation);
    if (!done && GetLastError() == ERROR_IO_PENDING)
    {
        if (WaitForSingleObject(operation.hEvent, timeout) != WAIT_OBJECT_0) CancelIoEx(device_.get(), &operation);
        DWORD bytes = 0;
        done = GetOverlappedResult(device_.get(), &operation, &bytes, TRUE);
    }
    if (done)
    {
        if (!write) std::copy_n(buffer, packet.size(), packet.begin());
        return true;
    }
    if (GetLastError() != ERROR_OPERATION_ABORTED) // it was disconnected
    {
        openError_ = GetLastError();
        close();
    }
    return false;
}

bool Kraken::send(const Packet& packet)
{
    Packet copy = packet;
    return transfer(true, copy, ReplyTimeout);
}

/// Sends a request and waits for its reply, which starts with the request's code plus one. Automatic readings
/// may arrive in between; they are discarded.
std::optional<Packet> Kraken::ask(std::initializer_list<BYTE> request)
{
    if (!device_) return {};
    HidD_FlushQueue(device_.get());
    Packet packet{};
    std::copy(request.begin(), request.end(), packet.begin());
    const BYTE kind = static_cast<BYTE>(packet[0] + 1), detail = packet[1];
    if (!send(packet)) return {};

    const ULONGLONG deadline = GetTickCount64() + ReplyTimeout;
    for (ULONGLONG now = GetTickCount64(); now < deadline; now = GetTickCount64())
    {
        Packet reply{};
        if (!transfer(false, reply, static_cast<DWORD>(deadline - now))) return {};
        if (reply[0] == kind && reply[1] == detail) return reply;
    }
    return {};
}

bool Kraken::accepted(std::initializer_list<BYTE> request)
{
    const auto reply = ask(request);
    return reply && (*reply)[14] == 1;
}

std::optional<KrakenStatus> Kraken::status()
{
    const auto reply = ask({0x74, 0x01});
    return reply ? parseStatus(*reply) : std::nullopt;
}

bool Kraken::setSpeed(Channel channel, const DutyTable& table) { return send(speedPacket(channel, table)); }

bool Kraken::setLight(const Light& light) { return send(lightPacket(light)); }

bool Kraken::setScreen(int brightness, int orientation)
{
    return send({0x30, 0x02, 0x01, static_cast<BYTE>(std::clamp(brightness, 0, 100)), 0, 0, 0x01, static_cast<BYTE>(orientation & 3)});
}

bool Kraken::showLiquid()
{
    photosReady_ = false;
    return accepted({0x38, 0x01, 0x02, 0x00});
}

bool Kraken::showImage(const std::vector<BYTE>& data)
{
    constexpr size_t HeaderSize = 20;
    const bool animated = data.size() > 4 && std::equal(data.begin(), data.begin() + 4, "GIF8");
    const size_t blocks = (data.size() + HeaderSize + 1023) / 1024;
    if (blocks > ScreenMemory || (!animated && data.size() != PhotoBytes)) return false;

    // Photos alternate between two slots: the hidden one is loaded and only then switched to, without flicker.
    // Anything else starts from empty memory, showing the pump's own view in the meantime.
    if (animated || !photosReady_)
    {
        if (!showLiquid()) return false;
        for (BYTE slot = 0; slot < AssetSlots; slot++) ask({0x32, 0x02, slot});
        nextPhoto_ = 0;
    }
    else ask({0x32, 0x02, nextPhoto_});

    const BYTE slot = animated ? 0 : nextPhoto_;
    const WORD start = static_cast<WORD>(slot * blocks), size = static_cast<WORD>(blocks);
    photosReady_ = false;
    if (!accepted({0x32, 0x01, slot, static_cast<BYTE>(slot + 1), LOBYTE(start), HIBYTE(start), LOBYTE(size), HIBYTE(size), 0x01})) return false;
    if (!ask({0x36, 0x01, slot})) return false;
    const bool sent = sendBulk(data, animated);
    ask({0x36, 0x02});
    if (!sent || !accepted({0x38, 0x01, 0x04, slot})) return false;
    photosReady_ = !animated;
    nextPhoto_ = slot ^ 1;
    return true;
}

bool Kraken::sendBulk(const std::vector<BYTE>& data, bool animated)
{
    const std::wstring path = findInterface(BulkInterface);
    const Handle file = own(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                        OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr));
    WINUSB_INTERFACE_HANDLE usb = nullptr;
    if (!file || !WinUsb_Initialize(file.get(), &usb)) return false;

    constexpr UCHAR Pipe = 0x02;
    ULONG timeout = 10000, written = 0;
    WinUsb_SetPipePolicy(usb, Pipe, PIPE_TRANSFER_TIMEOUT, sizeof timeout, &timeout);
    const DWORD size = static_cast<DWORD>(data.size());
    BYTE header[20] = {0x12, 0xFA, 0x01, 0xE8, 0xAB, 0xCD, 0xEF, 0x98, 0x76, 0x54, 0x32, 0x10, static_cast<BYTE>(animated ? 1 : 2)};
    memcpy(header + 16, &size, sizeof size);
    const bool sent = WinUsb_WritePipe(usb, Pipe, header, sizeof header, &written, nullptr) &&
                      WinUsb_WritePipe(usb, Pipe, const_cast<BYTE*>(data.data()), size, &written, nullptr) && written == size;
    WinUsb_Free(usb);
    return sent;
}
