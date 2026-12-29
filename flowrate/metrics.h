// The metrics that can be shown, with their name, unit and range. Used by the window, the mini mode and the screen.
#pragma once
#include <array>
#include <cmath>
#include <limits>
#include <string>

enum class Metric
{
    LiquidTemp, PumpSpeed, FanSpeed,
    CpuTemp, CpuLoad, CpuClock,
    GpuTemp, GpuLoad, GpuClock, GpuFan, GpuPower,
    MemoryLoad, Download, Upload,
    Count
};
constexpr int MetricCount = static_cast<int>(Metric::Count);

enum class Unit { Celsius, Percent, Megahertz, Rpm, BytesPerSecond };

struct MetricInfo
{
    const wchar_t* name;      // in full: "CPU temperature"
    const wchar_t* shortName; // for the mini mode and the screen: "CPU"
    Unit unit;
    double low, high; // range of the gauges
};
const MetricInfo& info(Metric metric);

using MetricSet = unsigned; // one bit per metric
constexpr MetricSet bit(Metric metric) { return 1u << static_cast<int>(metric); }
constexpr MetricSet AllMetrics = (1u << MetricCount) - 1;

constexpr double Missing = std::numeric_limits<double>::quiet_NaN();
constexpr int MaxCores = 64;

struct Readings
{
    std::array<double, MetricCount> values;
    int pumpDuty = 0, fanDuty = 0;
    double memoryUsed = 0, memoryTotal = 0, gpuMemoryUsed = 0, gpuMemoryTotal = 0; // bytes
    std::array<float, MaxCores> cores{};
    int coreCount = 0;
    bool krakenFound = false;

    Readings() { values.fill(Missing); }
    double& operator[](Metric metric) { return values[static_cast<int>(metric)]; }
    double operator[](Metric metric) const { return values[static_cast<int>(metric)]; }
};

/// The value ready to show. What could not be read comes out as a dash, never as zero.
struct Shown
{
    std::wstring number, unit;
};
Shown show(Metric metric, double value, bool fahrenheit);
std::wstring showText(Metric metric, double value, bool fahrenheit);
std::wstring showBytes(double bytes);
