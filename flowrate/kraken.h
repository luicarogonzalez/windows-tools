// USB communication with the Kraken Z: readings, curves, lights and screen. The protocol is the one documented by
// the liquidctl project. Every call waits for the device's reply, so they belong on the engine's thread.
#pragma once
#include "common.h"
#include "curve.h"
#include "lights.h"

#include <initializer_list>
#include <optional>

enum class Channel : BYTE { Pump = 1, Fan = 2 };
constexpr int MinimumPumpDuty = 20, MinimumFanDuty = 0;

struct KrakenStatus
{
    double liquid;
    int pumpRpm, pumpDuty, fanRpm, fanDuty;
};

constexpr int ScreenSize = 320;                                   // the screen is 320 × 320
constexpr size_t PhotoBytes = size_t{ScreenSize} * ScreenSize * 4; // red, green, blue and an unused byte

Packet speedPacket(Channel channel, const DutyTable& table);
std::optional<KrakenStatus> parseStatus(const Packet& reply);

class Kraken
{
public:
    bool open();
    void close();
    bool isOpen() const { return device_ != nullptr; }
    DWORD openError() const { return openError_; }
    const std::wstring& firmware() const { return firmware_; }
    int accessories() const { return accessories_; }

    std::optional<KrakenStatus> status();
    bool setSpeed(Channel channel, const DutyTable& table);
    bool setLight(const Light& light);
    bool setScreen(int brightness, int orientation);

    /// The pump's own view, with the liquid temperature. It does not need the app.
    bool showLiquid();
    /// A photo (PhotoBytes) or a 320 × 320 GIF, already rotated.
    bool showImage(const std::vector<BYTE>& data);

private:
    bool transfer(bool write, Packet& packet, DWORD timeout);
    bool send(const Packet& packet);
    std::optional<Packet> ask(std::initializer_list<BYTE> request);
    bool accepted(std::initializer_list<BYTE> request);
    bool sendBulk(const std::vector<BYTE>& data, bool animated);

    Handle device_, event_;
    DWORD writeSize_ = 0, readSize_ = 0; // message length according to the device itself
    DWORD openError_ = 0;
    std::wstring firmware_;
    int accessories_ = 0;
    bool photosReady_ = false; // the screen's memory is split into two slots for photos
    BYTE nextPhoto_ = 0;
};
