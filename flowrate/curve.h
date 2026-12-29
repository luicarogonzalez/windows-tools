// Speed curves: what percentage of power corresponds to each temperature.
#pragma once
#include <array>
#include <cstdint>

constexpr int CurveFirst = 20, CurveStep = 5, CurvePoints = 17; // 20, 25, ... 100 °C
using Curve = std::array<uint8_t, CurvePoints>;

// The pump stores a power for each degree of the liquid, from 20 to 59 °C, and applies it by itself even if the app is not running.
constexpr int TableFirst = 20, TableSize = 40;
using DutyTable = std::array<uint8_t, TableSize>;

int dutyAt(const Curve& curve, double temperature);

/// The table sent to the pump. The last degree is always 100%, whatever the curve.
DutyTable tableFromCurve(const Curve& curve, int minimum);

/// Keeps one power, but rises to 100% between 50 and 59 °C. It is the safety net for the modes in which the
/// app decides (fixed power, or a curve that follows the CPU or GPU): if the app closes, the pump still reacts.
DutyTable tableFromDuty(int duty, int minimum);
