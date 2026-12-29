// What the user chooses: profiles, mini mode and options. Saved in %APPDATA%\Flowrate\flowrate.ini.
#pragma once
#include "curve.h"
#include "metrics.h"
#include "lights.h"

#include <string>
#include <vector>

enum class Source { Liquid, Cpu, Gpu };
enum class Preset { Quiet, Performance, Fixed, Custom };

constexpr Curve DefaultCustomCurve{40, 40, 40, 45, 55, 70, 85, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100};

struct ChannelCooling
{
    Preset preset = Preset::Quiet;
    Source source = Source::Liquid;
    int fixedDuty = 60;
    Curve custom = DefaultCustomCurve;
    bool operator==(const ChannelCooling&) const = default;
};
/// The curve that corresponds to the choice; with fixed power it is flat.
Curve activeCurve(const ChannelCooling& cooling, bool pump);

enum class ScreenMode { Liquid, Single, Dual, Image };

struct Screen
{
    ScreenMode mode = ScreenMode::Liquid;
    Metric first = Metric::LiquidTemp, second = Metric::CpuTemp;
    COLORREF low = RGB(47, 168, 143), high = RGB(217, 130, 43), text = RGB(255, 255, 255), background = RGB(10, 16, 18);
    std::wstring image; // name within the images folder
    int brightness = 50;
    bool operator==(const Screen&) const = default;
};

struct Profile
{
    std::wstring name = L"Main";
    ChannelCooling pump, fan;
    Light light;
    Screen screen;
    std::vector<std::wstring> programs; // opening one of these .exe files activates the profile
};

struct MiniSettings
{
    bool visible = false, vertical = false, onTop = true, hotkey = true;
    MetricSet metrics = bit(Metric::LiquidTemp) | bit(Metric::CpuTemp) | bit(Metric::CpuClock) | bit(Metric::GpuTemp) | bit(Metric::GpuLoad) |
                        bit(Metric::FanSpeed);
    int opacity = 85, x = INT_MIN, y = INT_MIN;
};

struct Settings
{
    std::vector<Profile> profiles{Profile{}};
    int active = 0;
    int orientation = 0; // of the screen, in quarter turns
    bool fahrenheit = false, alerts = true;
    int alertAt = 50; // °C of the liquid
    MiniSettings mini;
    RECT window{}; // empty = default position

    Profile& profile() { return profiles[active]; }
    bool load();
    bool save() const;
};
