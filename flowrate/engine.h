// The thread that talks to the Kraken and the sensors. The interface tells it what should be in place and it keeps it that way: it
// compares with what it last sent and only sends what changed. If there is nothing to watch, it sleeps.
#pragma once
#include "settings.h"
#include "common.h"

#include <atomic>
#include <mutex>
#include <thread>

constexpr UINT WM_READINGS = WM_APP + 1; // there are new readings
constexpr UINT WM_ALERT = WM_APP + 2;    // wParam: Alert, lParam: value
enum class Alert { Hot, PumpStopped };

struct Plan
{
    ChannelCooling pump, fan;
    Light light;
    Screen screen;
    int orientation = 0;
    bool fahrenheit = false, alerts = true;
    int alertAt = 50;
};

enum class KrakenState { Searching, Connected, Missing, Busy };

class Engine
{
public:
    ~Engine() { stop(); }
    void start(HWND owner);
    void stop();

    void apply(const Plan& plan);
    /// Which metrics the interface needs now; 0 if nothing is showing.
    void watch(MetricSet metrics);
    /// The computer woke up or a device changed: everything has to be sent again.
    void reconnect();

    Readings readings() const;
    KrakenState krakenState() const { return state_; }
    std::wstring firmware() const;
    int accessories() const { return accessories_; }

private:
    void run();

    HWND owner_ = nullptr;
    std::thread thread_;
    Handle wake_;
    mutable std::mutex mutex_;
    Plan plan_;
    Readings readings_;
    std::wstring firmware_;
    MetricSet watched_ = 0;
    bool quit_ = false, reconnect_ = false;
    std::atomic<KrakenState> state_ = KrakenState::Searching;
    std::atomic<int> accessories_ = 0;
};

/// Decides the power when the curve depends on the CPU or GPU, whose temperature jumps a lot: smooths it and does
/// not change over tiny differences.
class ChipDuty
{
public:
    int update(const Curve& curve, double temperature, double seconds);
    void reset() { *this = {}; }

private:
    double smoothed_ = Missing;
    int duty_ = -1;
};
