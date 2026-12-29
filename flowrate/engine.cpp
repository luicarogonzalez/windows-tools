#include "engine.h"
#include "kraken.h"
#include "screen.h"
#include "sensors.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
constexpr DWORD VisibleInterval = 1000, LiveInterval = 2000, AlertInterval = 10'000, PrepareInterval = 300;
constexpr MetricSet KrakenMetrics = bit(Metric::LiquidTemp) | bit(Metric::PumpSpeed) | bit(Metric::FanSpeed);

bool followsChip(const ChannelCooling& cooling) { return cooling.preset != Preset::Fixed && cooling.source != Source::Liquid; }
Metric chipMetric(const ChannelCooling& cooling) { return cooling.source == Source::Cpu ? Metric::CpuTemp : Metric::GpuTemp; }
} // namespace

int ChipDuty::update(const Curve& curve, double temperature, double seconds)
{
    constexpr double Settle = 6; // seconds it takes to follow a change
    constexpr int WithoutReading = 70, SmallestStep = 2;
    if (std::isnan(temperature)) return duty_ = std::max(duty_, WithoutReading); // without a reading, better too much
    smoothed_ = std::isnan(smoothed_) ? temperature : smoothed_ + (temperature - smoothed_) * (1 - std::exp(-seconds / Settle));
    const int wanted = dutyAt(curve, smoothed_);
    if (duty_ < 0 || std::abs(wanted - duty_) >= SmallestStep) duty_ = wanted;
    return duty_;
}

void Engine::start(HWND owner)
{
    owner_ = owner;
    wake_ = own(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    thread_ = std::thread([this] { run(); });
}

void Engine::stop()
{
    if (!thread_.joinable()) return;
    {
        const std::scoped_lock lock(mutex_);
        quit_ = true;
    }
    SetEvent(wake_.get());
    thread_.join();
}

void Engine::apply(const Plan& plan)
{
    const std::scoped_lock lock(mutex_);
    plan_ = plan;
    SetEvent(wake_.get());
}

void Engine::watch(MetricSet metrics)
{
    const std::scoped_lock lock(mutex_);
    if (watched_ == metrics) return;
    watched_ = metrics;
    SetEvent(wake_.get());
}

void Engine::reconnect()
{
    const std::scoped_lock lock(mutex_);
    reconnect_ = true;
    SetEvent(wake_.get());
}

Readings Engine::readings() const
{
    const std::scoped_lock lock(mutex_);
    return readings_;
}

std::wstring Engine::firmware() const
{
    const std::scoped_lock lock(mutex_);
    return firmware_;
}

void Engine::run()
{
    Sensors sensors;
    Kraken kraken;

    // The last thing the pump received. Empty = it has to be sent.
    std::optional<DutyTable> sentPump, sentFan;
    std::optional<Light> sentLight;
    std::optional<std::pair<int, int>> sentScreen;
    std::wstring sentImage;
    const auto forget = [&] { sentPump.reset(), sentFan.reset(), sentLight.reset(), sentScreen.reset(), sentImage.clear(); };

    ChipDuty pumpDuty, fanDuty;
    Handle preparing;             // process that is converting an image
    std::wstring failedImage;     // do not insist on one that could not be converted
    ULONGLONG retryScreenAt = 0, retryOpenAt = 0, lastTick = GetTickCount64();
    int openTries = 0, stoppedReads = 0;
    bool hot = false, pumpStopped = false;
    DWORD interval = 0;

    for (;;)
    {
        WaitForSingleObject(wake_.get(), interval);
        Plan plan;
        MetricSet watched;
        Readings now;
        bool reconnect;
        {
            const std::scoped_lock lock(mutex_);
            if (quit_) return;
            plan = plan_;
            watched = watched_;
            now = readings_;
            reconnect = std::exchange(reconnect_, false);
        }
        const ULONGLONG tick = GetTickCount64();
        const double seconds = (tick - lastTick) / 1000.0;
        lastTick = tick;

        if (reconnect)
        {
            kraken.close();
            openTries = 0;
            retryOpenAt = 0;
        }
        if (!kraken.isOpen() && tick >= retryOpenAt)
        {
            forget();
            const bool opened = kraken.open();
            openTries++;
            // It may take a while to appear after power-on. After some time, the Windows notice on connection is enough.
            retryOpenAt = openTries < 30 ? tick + 2000 : tick + 60'000;
            state_ = opened ? KrakenState::Connected : kraken.openError() == ERROR_SHARING_VIOLATION ? KrakenState::Busy : KrakenState::Missing;
            accessories_ = kraken.accessories();
            const std::scoped_lock lock(mutex_);
            firmware_ = kraken.firmware();
        }

        const bool live = screenMetrics(plan.screen) != 0 || followsChip(plan.pump) || followsChip(plan.fan) || (plan.light.on && plan.light.byTemperature);
        MetricSet wanted = watched | screenMetrics(plan.screen);
        for (const ChannelCooling* cooling : {&plan.pump, &plan.fan})
            if (followsChip(*cooling)) wanted |= bit(chipMetric(*cooling));
        sensors.read(wanted, now);

        for (const Metric metric : {Metric::LiquidTemp, Metric::PumpSpeed, Metric::FanSpeed}) now[metric] = Missing;
        if ((wanted & KrakenMetrics) || live || plan.alerts)
        {
            if (const auto status = kraken.status())
            {
                now[Metric::LiquidTemp] = status->liquid;
                now[Metric::PumpSpeed] = status->pumpRpm;
                now[Metric::FanSpeed] = status->fanRpm;
                now.pumpDuty = status->pumpDuty;
                now.fanDuty = status->fanDuty;
            }
        }

        // Cooling: with the liquid, the pump decides on its own; with the CPU or GPU, the app decides.
        const auto cool = [&](Channel channel, const ChannelCooling& cooling, ChipDuty& chip, std::optional<DutyTable>& sent) {
            const bool pump = channel == Channel::Pump;
            const int minimum = pump ? MinimumPumpDuty : MinimumFanDuty;
            const Curve curve = activeCurve(cooling, pump);
            DutyTable table;
            if (followsChip(cooling)) table = tableFromDuty(chip.update(curve, now[chipMetric(cooling)], seconds), minimum);
            else
            {
                chip.reset();
                table = cooling.preset == Preset::Fixed ? tableFromDuty(cooling.fixedDuty, minimum) : tableFromCurve(curve, minimum);
            }
            if (sent != table && kraken.setSpeed(channel, table)) sent = table;
        };
        if (kraken.isOpen())
        {
            cool(Channel::Pump, plan.pump, pumpDuty, sentPump);
            cool(Channel::Fan, plan.fan, fanDuty, sentFan);

            Light light = plan.light;
            if (light.on && light.byTemperature && light.colors.size() > 1)
            {
                const double liquid = std::isnan(now[Metric::LiquidTemp]) ? 25 : now[Metric::LiquidTemp];
                light.effect = 0;
                light.colors = {mix(light.colors[0], light.colors[1], (std::round(liquid) - 25) / 20)};
            }
            if (sentLight != light && kraken.setLight(light)) sentLight = light;

            const std::pair screen{plan.screen.brightness, plan.orientation};
            if (sentScreen != screen && kraken.setScreen(screen.first, screen.second)) sentScreen = screen;
        }

        // Screen.
        if (preparing && WaitForSingleObject(preparing.get(), 0) == WAIT_OBJECT_0)
        {
            DWORD code = 1;
            GetExitCodeProcess(preparing.get(), &code);
            preparing.reset();
            if (code != 0) failedImage = plan.screen.image;
        }
        if (kraken.isOpen() && !preparing && tick >= retryScreenAt)
        {
            const bool noImage = plan.screen.mode == ScreenMode::Image && (plan.screen.image.empty() || plan.screen.image == failedImage);
            Screen screen = plan.screen;
            if (noImage) screen.mode = ScreenMode::Liquid;
            const std::wstring key = screenKey(screen, now, plan.fahrenheit) + format(L"|%d", plan.orientation);
            if (key != sentImage)
            {
                bool shown = false;
                if (screen.mode == ScreenMode::Liquid) shown = kraken.showLiquid();
                else if (screen.mode == ScreenMode::Image)
                {
                    const std::wstring ready = readyImagePath(screen.image, plan.orientation);
                    if (const auto data = readFile(ready); !data.empty()) shown = kraken.showImage(data);
                    else preparing = startHelper(format(L"--prepare %d \"", plan.orientation) + screen.image + L"\"");
                }
                else
                {
                    Canvas canvas;
                    if (canvas.resize(ScreenSize, ScreenSize))
                    {
                        drawScreen(canvas, screen, now, plan.fahrenheit);
                        shown = kraken.showImage(photoFrom(canvas, plan.orientation));
                    }
                }
                if (shown) sentImage = key;
                else if (!preparing) retryScreenAt = tick + 5000;
            }
        }

        // Alerts.
        if (plan.alerts && kraken.isOpen() && !std::isnan(now[Metric::LiquidTemp]))
        {
            const double liquid = now[Metric::LiquidTemp];
            if (!hot && liquid >= plan.alertAt) PostMessageW(owner_, WM_ALERT, static_cast<WPARAM>(Alert::Hot), std::lround(liquid));
            hot = liquid >= plan.alertAt - (hot ? 3 : 0); // do not repeat if it hovers around the limit
            stoppedReads = now[Metric::PumpSpeed] < 100 ? stoppedReads + 1 : 0;
            if (!pumpStopped && stoppedReads >= 3) PostMessageW(owner_, WM_ALERT, static_cast<WPARAM>(Alert::PumpStopped), 0);
            pumpStopped = stoppedReads >= 3;
        }

        now.krakenFound = kraken.isOpen();
        {
            const std::scoped_lock lock(mutex_);
            readings_ = now;
        }
        if (watched) PostMessageW(owner_, WM_READINGS, 0, 0);

        interval = watched ? VisibleInterval : live ? LiveInterval : plan.alerts ? AlertInterval : INFINITE;
        if (preparing) interval = std::min(interval, PrepareInterval);
        if (!kraken.isOpen() || retryScreenAt > tick) interval = std::min<DWORD>(interval, openTries < 30 ? 2000 : 60'000);
    }
}
