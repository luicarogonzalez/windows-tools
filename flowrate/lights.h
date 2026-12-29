// Light effects the pump can produce by itself.
#pragma once
#include "common.h"

#include <array>
#include <vector>

struct LightEffect
{
    const wchar_t* name;
    BYTE mode, variant;
    int speedScale;           // row in the timing table; 0 = has no speed
    int minColors, maxColors; // 0 = brings its own colors
    BYTE flags;               // the effect's motion flag
    BYTE timing;
    bool hasDirection;
};

constexpr LightEffect LightEffects[] = {
    {L"Fixed color", 0x00, 0x00, 0, 1, 1, 0x00, 0x00, false},
    {L"Fading", 0x01, 0x00, 1, 1, 8, 0x00, 0x08, false},
    {L"Pulse", 0x06, 0x00, 5, 1, 8, 0x00, 0x08, false},
    {L"Breathing", 0x07, 0x00, 6, 1, 8, 0x00, 0x08, false},
    {L"Candle", 0x08, 0x00, 0, 1, 1, 0x00, 0x00, false},
    {L"Starry night", 0x09, 0x00, 5, 1, 1, 0x01, 0x00, false},
    {L"Marquee", 0x03, 0x04, 2, 1, 1, 0x04, 0x00, true},
    {L"Covering marquee", 0x04, 0x00, 2, 1, 8, 0x04, 0x00, true},
    {L"Alternating", 0x05, 0x04, 3, 1, 2, 0x00, 0x00, false},
    {L"Moving alternating", 0x05, 0x04, 4, 1, 2, 0x01, 0x00, true},
    {L"Two halves", 0x0E, 0x00, 7, 1, 2, 0x00, 0x05, false},
    {L"Loading", 0x10, 0x00, 8, 1, 1, 0x00, 0x04, false},
    {L"Spectrum", 0x02, 0x00, 2, 0, 0, 0x00, 0x00, true},
    {L"Rainbow", 0x0B, 0x00, 2, 0, 0, 0x00, 0x00, true},
    {L"Wide rainbow", 0x0C, 0x00, 2, 0, 0, 0x00, 0x00, true},
    {L"Pulsing rainbow", 0x0D, 0x00, 2, 0, 0, 0x00, 0x00, true},
};
constexpr int LightEffectCount = ARRAYSIZE(LightEffects);

struct Light
{
    bool on = true;
    bool byTemperature = false; // the color follows the liquid temperature, from colors[0] to colors[1]
    int effect = 0;
    int speed = 2; // 0 = slowest, 4 = fastest
    bool backward = false;
    std::vector<COLORREF> colors{RGB(47, 168, 143), RGB(217, 130, 43)};
    bool operator==(const Light&) const = default;
};

using Packet = std::array<BYTE, 64>;
Packet lightPacket(const Light& light);
