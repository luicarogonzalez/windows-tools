// Checks what can be verified without the pump: curves, USB messages, settings, rotations and images.
#include "settings.h"
#include "kraken.h"
#include "engine.h"
#include "screen.h"
#include "prepare.h"

#include <cstdio>

namespace
{
int failures = 0;
void check(bool passed, const char* what)
{
    if (!passed) failures++;
    printf("%s %s\n", passed ? "ok    " : "FAILED", what);
}

void curves()
{
    Curve curve;
    for (int i = 0; i < CurvePoints; i++) curve[i] = static_cast<uint8_t>(20 + i * 5);
    check(dutyAt(curve, 20) == 20 && dutyAt(curve, 0) == 20, "curve: below the range it uses the first point");
    check(dutyAt(curve, 22.5) == 23 && dutyAt(curve, 25) == 25, "curve: interpolates between points");
    check(dutyAt(curve, 140) == 100, "curve: above the range it uses the last one");
    curve.fill(0);
    const DutyTable low = tableFromCurve(curve, MinimumPumpDuty);
    check(low.front() == 20 && low[38] == 20, "curve: respects the pump's minimum");
    check(low.back() == 100, "curve: always 100% at 59 °C, even if the curve says 0");
    const DutyTable held = tableFromDuty(30, 0);
    check(held.front() == 30 && held[30] == 30 && held[35] > 30 && held.back() == 100, "fixed power: rises by itself from 50 to 59 °C");

    ChipDuty chip;
    for (int i = 0; i < CurvePoints; i++) curve[i] = static_cast<uint8_t>(i * 6);
    check(chip.update(curve, Missing, 1) == 70, "no chip temperature: 70%, not the minimum");
    chip.reset();
    const int start = chip.update(curve, 40, 1), jump = chip.update(curve, 90, 1);
    check(start == 24 && jump > start && jump < 60, "chip jump: rises gradually");
    int settled = 0;
    for (int i = 0; i < 40; i++) settled = chip.update(curve, 90, 2);
    check(std::abs(settled - 84) <= 2, "chip jump: ends at what the curve says");
}

void messages()
{
    Light light;
    light.colors = {RGB(0xAA, 0x00, 0xFF)};
    const Packet fixed = lightPacket(light);
    const BYTE expected[] = {0x2A, 0x04, 0x01, 0x01, 0x00, 0x32, 0x00, 0x00, 0xAA, 0xFF};
    check(std::equal(std::begin(expected), std::end(expected), fixed.begin()), "fixed light: header and color in green, red, blue order");
    check(fixed[55] == 0 && fixed[56] == 1 && fixed[57] == 0 && fixed[58] == 40 && fixed[59] == 3, "fixed light: end of the message");
    light.effect = 6;
    light.backward = true;
    light.speed = 0;
    const Packet chase = lightPacket(light);
    check(chase[4] == 3 && chase[5] == 0x5E && chase[6] == 1 && chase[55] == 6 && chase[59] == 4, "marquee, backward and slow");
    light.on = false;
    const Packet off = lightPacket(light);
    check(off[4] == 0 && off[7] == 0 && off[8] == 0 && off[9] == 0 && off[56] == 1, "lights off: fixed black");

    const Packet speed = speedPacket(Channel::Fan, tableFromDuty(50, 0));
    check(speed[0] == 0x72 && speed[1] == 2 && speed[2] == 0 && speed[3] == 0 && speed[4] == 50 && speed[43] == 100 && speed[44] == 0, "speed message");

    Packet reply{0x75, 0x01};
    reply[15] = 31, reply[16] = 7, reply[17] = 0x3A, reply[18] = 0x07, reply[19] = 80, reply[23] = 0x20, reply[24] = 0x03, reply[25] = 45;
    const auto status = parseStatus(reply);
    check(status && std::abs(status->liquid - 31.7) < .01 && status->pumpRpm == 1850 && status->pumpDuty == 80 && status->fanRpm == 800 && status->fanDuty == 45,
          "status reading");
    reply[15] = reply[16] = 0xFF;
    check(!parseStatus(reply), "status reading: a sensor failure is not taken as a temperature");
}

void settings()
{
    Settings saved;
    saved.profiles[0].name = L"Game ñandú";
    saved.profiles[0].programs = {L"wow.exe", L"other game.exe"};
    saved.profiles[0].pump = {Preset::Custom, Source::Gpu, 77, {}};
    saved.profiles[0].pump.custom.fill(33);
    saved.profiles[0].light.colors = {RGB(1, 2, 3), RGB(255, 128, 0)};
    saved.profiles[0].screen = {ScreenMode::Image, Metric::GpuLoad, Metric::Upload, RGB(1, 1, 1), RGB(2, 2, 2), RGB(3, 3, 3), RGB(4, 4, 4), L"a = b.gif", 12};
    saved.profiles.push_back(Profile{});
    saved.active = 1;
    saved.orientation = 2;
    saved.mini.x = -1200;
    saved.save();
    Settings loaded;
    check(loaded.load() && loaded.profiles.size() == 2 && loaded.active == 1 && loaded.orientation == 2 && loaded.mini.x == -1200, "settings: general options");
    const Profile &a = saved.profiles[0], &b = loaded.profiles[0];
    check(a.name == b.name && a.programs == b.programs && a.pump == b.pump && a.fan == b.fan && a.light == b.light && a.screen == b.screen, "settings: identical profile after saving and loading");

    const char broken[] = "[general]\nprofile=99\norientation=-4\n[profile 0]\npumpCurve=1,2\neffect=500\nmetric1=900\nbrightness=\n";
    writeFile(dataFolder() + L"\\flowrate.ini", broken, sizeof broken - 1);
    Settings odd;
    check(odd.load() && odd.active == 0 && odd.orientation == 0 && odd.profiles[0].pump == ChannelCooling{} && odd.profiles[0].light.effect == LightEffectCount - 1,
          "settings: a damaged file does not break anything");
}

void images(const wchar_t* gif)
{
    Canvas canvas;
    canvas.resize(ScreenSize, ScreenSize);
    canvas.fill(RGB(0, 0, 0));
    canvas.pixels()[0] = 0x123456; // top left
    const auto at = [](const std::vector<BYTE>& photo, int x, int y) { const BYTE* p = &photo[(size_t(y) * ScreenSize + x) * 4]; return p[0] == 0x12 && p[1] == 0x34 && p[2] == 0x56; };
    check(at(photoFrom(canvas, 0), 0, 0) && at(photoFrom(canvas, 1), 319, 0) && at(photoFrom(canvas, 2), 319, 319) && at(photoFrom(canvas, 3), 0, 319), "photo rotations");

    if (!gif) return;
    CopyFileW(gif, (imagesFolder() + L"\\test.gif").c_str(), FALSE);
    check(prepareImage(L"test.gif", 2) == 0, "GIF: conversion");
    const auto ready = readFile(readyImagePath(L"test.gif", 2));
    check(ready.size() > 1000 && !memcmp(ready.data(), "GIF89a", 6) && MAKEWORD(ready[6], ready[7]) == 320 && MAKEWORD(ready[8], ready[9]) == 320, "GIF: 320 × 320");
    check(ready[10] & 0x80, "GIF: has a global color table");
    check(readFile(thumbnailPath(L"test.gif")).size() == size_t{ThumbnailSize} * ThumbnailSize * 4, "GIF: thumbnail");
    check(prepareImage(L"..\\flowrate.ini", 0) != 0 && prepareImage(L"does not exist.png", 0) != 0, "image that is missing or outside the folder: an error, not a crash");
}
} // namespace

int wmain(int count, wchar_t** arguments)
{
    SetConsoleOutputCP(CP_UTF8);
    curves();
    messages();
    settings();
    images(count > 1 ? arguments[1] : nullptr);
    printf(failures ? "\n%d failures\n" : "\nAll good\n", failures);
    return failures;
}
