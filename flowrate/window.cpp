#include "window.h"
#include "screen.h"
#include "prepare.h"

#include <commdlg.h>
#include <tlhelp32.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

#pragma comment(lib, "comdlg32.lib")

namespace
{
constexpr wchar_t WindowClass[] = L"FlowrateWindow";
constexpr int SideWidth = 188, Margin = 24, Gap = 12, HistoryPoints = 60;
constexpr int DefaultWidth = 1000, DefaultHeight = 660, MinimumWidth = 940, MinimumHeight = 620;

RECT inset(RECT area, int by)
{
    InflateRect(&area, -by, -by);
    return area;
}

bool contains(const RECT& area, POINT point) { return PtInRect(&area, point) != 0; }

/// Horizontal part number "index" out of "count", with a gap.
RECT column(const RECT& area, int index, int count, int gap)
{
    const int width = (area.right - area.left - gap * (count - 1)) / count, left = area.left + index * (width + gap);
    return {left, area.top, index == count - 1 ? area.right : left + width, area.bottom};
}

const wchar_t* const PresetNames[] = {L"Quiet", L"Boost", L"Fixed", L"Custom"};
const wchar_t* const SourceNames[] = {L"Liquid", L"CPU", L"GPU"};
} // namespace

MainWindow::~MainWindow()
{
    if (window_) DestroyWindow(window_);
}

void MainWindow::show()
{
    if (window_)
    {
        if (IsIconic(window_)) ShowWindow(window_, SW_RESTORE);
        SetForegroundWindow(window_);
        return;
    }
    WNDCLASSEXW type{sizeof type};
    type.lpfnWndProc = windowProc;
    type.hInstance = app_.instance();
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hIcon = LoadIconW(app_.instance(), MAKEINTRESOURCEW(1));
    type.lpszClassName = WindowClass;
    RegisterClassExW(&type);

    sensorDriver_ = RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\PawnIO", L"Type", RRF_RT_REG_DWORD, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    readings_ = app_.engine.readings();
    dpi_ = static_cast<int>(GetDpiForSystem());

    RECT place = app_.settings.window;
    const bool saved = place.right - place.left > 200 && MonitorFromRect(&place, MONITOR_DEFAULTTONULL);
    if (!saved)
    {
        RECT work;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int width = px(DefaultWidth), height = px(DefaultHeight);
        place.left = work.left + (work.right - work.left - width) / 2;
        place.top = work.top + (work.bottom - work.top - height) / 2;
        place.right = place.left + width;
        place.bottom = place.top + height;
    }
    CreateWindowExW(0, WindowClass, AppName, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, place.left, place.top, place.right - place.left, place.bottom - place.top,
                    nullptr, nullptr, app_.instance(), this);
    if (!window_) return;
    dpi_ = static_cast<int>(GetDpiForWindow(window_));
    createFonts();
    themeTitleBar(window_, app_.theme.dark);
    ShowWindow(window_, SW_SHOW);
    SetForegroundWindow(window_);
    app_.updateWatch();
}

MetricSet MainWindow::metrics() const
{
    if (!window_ || IsIconic(window_)) return 0;
    if (page_ == Page::Summary) return AllMetrics;
    MetricSet wanted = bit(Metric::LiquidTemp) | bit(Metric::PumpSpeed) | bit(Metric::FanSpeed);
    if (page_ == Page::Cooling) wanted |= bit(Metric::CpuTemp) | bit(Metric::GpuTemp);
    if (page_ == Page::Screen) wanted |= screenMetrics(app_.settings.profiles[app_.currentProfile()].screen);
    return wanted;
}

void MainWindow::onReadings(const Readings& readings)
{
    readings_ = readings;
    for (int i = 0; i < MetricCount; i++)
    {
        history_[i].push_back(static_cast<float>(readings.values[i]));
        if (history_[i].size() > HistoryPoints) history_[i].pop_front();
    }
    refresh();
}

void MainWindow::onThemeChanged()
{
    if (!window_) return;
    themeTitleBar(window_, app_.theme.dark);
    refresh();
}

void MainWindow::createFonts()
{
    deleteFonts();
    fonts_.text = makeFont(px(14), FW_NORMAL);
    fonts_.strong = makeFont(px(14), FW_SEMIBOLD);
    fonts_.caption = makeFont(px(12), FW_NORMAL);
    fonts_.title = makeFont(px(24), FW_SEMIBOLD);
    fonts_.value = makeFont(px(38), FW_SEMIBOLD);
    fonts_.medium = makeFont(px(20), FW_SEMIBOLD);
    fonts_.icons = makeFont(px(16), FW_NORMAL, false, L"Segoe MDL2 Assets");
}

void MainWindow::deleteFonts()
{
    for (const HFONT font : {fonts_.text, fonts_.strong, fonts_.caption, fonts_.title, fonts_.value, fonts_.medium, fonts_.icons})
        if (font) DeleteObject(font);
    fonts_ = {};
}

// ---------------------------------------------------------------- Common pieces

/// Registers a zone and says whether the mouse is over it.
bool MainWindow::zone(const RECT& area, std::function<void()> click, std::function<void(POINT)> drag, std::function<void(int)> step)
{
    const int index = static_cast<int>(zones_.size());
    zones_.push_back({area, std::move(click), std::move(drag), std::move(step)});
    if (focusVisible_ && focus_ == index)
    {
        const RECT outer = inset(area, -px(3));
        for (const RECT& side : {RECT{outer.left, outer.top, outer.right, outer.top + px(2)}, RECT{outer.left, outer.bottom - px(2), outer.right, outer.bottom},
                                 RECT{outer.left, outer.top, outer.left + px(2), outer.bottom}, RECT{outer.right - px(2), outer.top, outer.right, outer.bottom}})
            canvas_.box(side, 0, app_.theme.text);
    }
    return contains(area, mouse_) && (pressed_ < 0 || pressed_ == index);
}

void MainWindow::title(RECT& page, const std::wstring& text, const std::wstring& detail)
{
    canvas_.text(text, {page.left, page.top, page.right, page.top + px(32)}, fonts_.title, app_.theme.text);
    page.top += px(32);
    if (!detail.empty())
    {
        canvas_.text(detail, {page.left, page.top, page.right, page.top + px(20)}, fonts_.text, app_.theme.dim);
        page.top += px(20);
    }
    page.top += px(16);
}

void MainWindow::panel(const RECT& area) { canvas_.box(area, static_cast<float>(px(8)), app_.theme.panel); }

void MainWindow::button(const RECT& area, const std::wstring& text, std::function<void()> click, bool selected, bool enabled)
{
    const Theme& theme = app_.theme;
    const bool hovered = enabled && zone(area, std::move(click));
    canvas_.box(area, static_cast<float>(px(5)), selected ? theme.accent : hovered ? theme.hover : theme.control);
    canvas_.text(text, inset(area, px(4)), selected ? fonts_.strong : fonts_.text, selected ? theme.accentText : enabled ? theme.text : theme.dim, DT_CENTER | DT_VCENTER);
}

void MainWindow::segments(RECT area, const std::vector<std::wstring>& options, int selected, std::function<void(int)> choose, bool enabled)
{
    canvas_.box(area, static_cast<float>(px(6)), app_.theme.control);
    area = inset(area, px(3));
    const int count = static_cast<int>(options.size());
    for (int i = 0; i < count; i++)
    {
        const RECT part = column(area, i, count, px(2));
        const bool hovered = enabled && zone(part, [choose, i] { choose(i); });
        const bool on = enabled && i == selected;
        if (on || hovered) canvas_.box(part, static_cast<float>(px(4)), on ? app_.theme.accent : app_.theme.hover);
        canvas_.text(options[i], part, on ? fonts_.strong : fonts_.text, on ? app_.theme.accentText : enabled ? app_.theme.text : app_.theme.dim, DT_CENTER | DT_VCENTER);
    }
}

void MainWindow::toggle(const RECT& area, const std::wstring& text, bool value, std::function<void(bool)> change)
{
    const Theme& theme = app_.theme;
    const bool hovered = zone(area, [change = std::move(change), value] { change(!value); });
    const int width = px(36), height = px(20), middle = (area.top + area.bottom) / 2;
    const RECT track{area.right - width, middle - height / 2, area.right, middle + height / 2};
    canvas_.box(track, static_cast<float>(height), value ? theme.accent : hovered ? theme.hover : theme.control);
    const float x = static_cast<float>(value ? track.right - height / 2 : track.left + height / 2);
    canvas_.disc({x, static_cast<float>(middle)}, height * .32f, value ? theme.accentText : theme.dim);
    canvas_.text(text, {area.left, area.top, track.left - px(8), area.bottom}, fonts_.text, theme.text);
}

void MainWindow::slider(const RECT& area, const std::wstring& text, const std::wstring& shown, int value, int low, int high, std::function<void(int)> change)
{
    const Theme& theme = app_.theme;
    const int half = px(22);
    canvas_.text(text, {area.left, area.top, area.right - px(70), area.top + half}, fonts_.text, theme.text);
    canvas_.text(shown, {area.right - px(70), area.top, area.right, area.top + half}, fonts_.strong, theme.text, DT_RIGHT | DT_VCENTER);
    const int left = area.left + px(8), right = area.right - px(8), middle = area.top + half + px(12);
    const auto drag = [=](POINT point) { change(std::clamp(static_cast<int>(std::lround(low + double(point.x - left) * (high - low) / (right - left))), low, high)); };
    zone({area.left, area.top + half, area.right, area.top + half + px(24)}, {}, drag, [=](int by) { change(std::clamp(value + by * std::max(1, (high - low) / 20), low, high)); });
    const float x = left + static_cast<float>(right - left) * (value - low) / (high - low);
    canvas_.box({left - px(2), middle - px(2), right + px(2), middle + px(2)}, static_cast<float>(px(2)), theme.control);
    canvas_.box({left - px(2), middle - px(2), static_cast<int>(x), middle + px(2)}, static_cast<float>(px(2)), theme.accent);
    canvas_.disc({x, static_cast<float>(middle)}, static_cast<float>(px(8)), theme.accent);
}

void MainWindow::meter(const RECT& area, double fraction)
{
    canvas_.box(area, static_cast<float>(px(3)), app_.theme.control);
    if (!(fraction > 0)) return;
    RECT part = area;
    part.right = area.left + std::max(area.bottom - area.top, std::lround((area.right - area.left) * std::min(1.0, fraction)));
    canvas_.box(part, static_cast<float>(px(3)), app_.theme.accent);
}

/// A metric's last minute. Hovering shows the value at that moment.
void MainWindow::history(const RECT& area, Metric metric)
{
    const Theme& theme = app_.theme;
    const auto& values = history_[static_cast<int>(metric)];
    canvas_.box({area.left, area.bottom - 1, area.right, area.bottom}, 0, theme.line);
    const MetricInfo& range = info(metric);
    double low = range.low, high = range.high;
    if (range.unit == Unit::BytesPerSecond) // the network has no useful maximum: it adapts to what there was
    {
        high = 100e3;
        for (const float item : values)
            if (!std::isnan(item)) high = std::max<double>(high, item);
    }
    const float step = static_cast<float>(area.right - area.left - px(5)) / (HistoryPoints - 1);
    const float height = static_cast<float>(area.bottom - area.top - px(6));
    std::vector<Point> points;
    const Point* nearest = nullptr;
    size_t nearestIndex = 0;
    for (size_t i = 0; i < values.size(); i++)
    {
        if (std::isnan(values[i])) continue;
        const double amount = std::clamp((values[i] - low) / (high - low), 0.0, 1.0);
        points.push_back({area.left + step * (HistoryPoints - values.size() + i), area.bottom - 2 - height * static_cast<float>(amount)});
    }
    if (points.empty()) return;
    canvas_.wash(points, static_cast<float>(area.bottom - 1), theme.accent, .12f);
    canvas_.path(points, static_cast<float>(px(2)), theme.accent);
    if (contains(area, mouse_) && pressed_ < 0)
        for (size_t i = 0; i < points.size(); i++)
            if (!nearest || std::abs(points[i].x - mouse_.x) < std::abs(nearest->x - mouse_.x)) nearest = &points[i], nearestIndex = i;
    const Point marked = nearest ? *nearest : points.back();
    canvas_.disc(marked, static_cast<float>(px(6)), theme.panel);
    canvas_.disc(marked, static_cast<float>(px(4)), theme.accent);
    if (!nearest) return;

    const size_t ago = points.size() - 1 - nearestIndex, index = values.size() - 1 - ago;
    const std::wstring text = showText(metric, values[index], app_.settings.fahrenheit) + (ago ? format(L" · %zu s ago", ago) : L" · now");
    const int width = canvas_.measure(text, fonts_.caption).cx + px(12);
    const int left = std::clamp(static_cast<int>(marked.x) - width / 2, static_cast<int>(area.left), static_cast<int>(area.right) - width);
    canvas_.line({marked.x, static_cast<float>(area.top)}, {marked.x, static_cast<float>(area.bottom)}, 1, theme.dim, .6f);
    const RECT bubble{left, area.top - px(4), left + width, area.top + px(16)};
    canvas_.box(bubble, static_cast<float>(px(4)), theme.hover);
    canvas_.text(text, bubble, fonts_.caption, theme.text, DT_CENTER | DT_VCENTER);
}

void MainWindow::hero(const RECT& area, Metric metric)
{
    const Shown shown = ::show(metric, readings_[metric], app_.settings.fahrenheit);
    canvas_.text(shown.number, area, fonts_.value, app_.theme.text);
    const int width = canvas_.measure(shown.number, fonts_.value).cx;
    canvas_.text(shown.unit, {area.left + width + px(4), area.top + px(9), area.right, area.bottom}, fonts_.text, app_.theme.dim);
}

void MainWindow::swatch(const RECT& area, COLORREF& color)
{
    const bool hovered = zone(area, [this, target = &color] {
        static COLORREF recent[16];
        CHOOSECOLORW dialog{sizeof dialog, window_, nullptr, *target, recent, CC_FULLOPEN | CC_RGBINIT};
        if (!ChooseColorW(&dialog)) return;
        *target = dialog.rgbResult;
        app_.changed();
    });
    canvas_.box(area, static_cast<float>(px(6)), hovered ? app_.theme.text : app_.theme.line);
    canvas_.box(inset(area, px(2)), static_cast<float>(px(4)), color);
}

void MainWindow::metricButton(const RECT& area, const std::wstring& label, Metric& metric)
{
    canvas_.text(label, {area.left, area.top, area.left + px(90), area.bottom}, fonts_.text, app_.theme.text);
    const RECT box{area.left + px(90), area.top, area.right, area.bottom};
    button(box, info(metric).name, [this, target = &metric, box] {
        std::vector<std::wstring> names;
        for (int i = 0; i < MetricCount; i++) names.push_back(info(static_cast<Metric>(i)).name);
        POINT at{box.left, box.bottom};
        ClientToScreen(window_, &at);
        const int chosen = app_.menu(window_, at, names, [&](int i) { return i == static_cast<int>(*target); });
        if (chosen < 0) return;
        *target = static_cast<Metric>(chosen);
        app_.changed();
        app_.updateWatch();
    });
}

// ---------------------------------------------------------------- Drawing

void MainWindow::paint()
{
    PAINTSTRUCT paint;
    const HDC target = BeginPaint(window_, &paint);
    RECT client;
    GetClientRect(window_, &client);
    if (client.right > 0 && client.bottom > 0 && canvas_.resize(client.right, client.bottom))
    {
        zones_.clear();
        canvas_.fill(app_.theme.window);
        drawNavigation();
        const RECT page{px(SideWidth + Margin), px(18), client.right - px(Margin), client.bottom - px(18)};
        switch (page_)
        {
        case Page::Summary: drawSummary(page); break;
        case Page::Cooling: drawCooling(page); break;
        case Page::Lights: drawLights(page); break;
        case Page::Screen: drawScreenPage(page); break;
        case Page::Profiles: drawProfiles(page); break;
        case Page::Computer: drawComputer(page); break;
        default: drawOptions(page); break;
        }
        BitBlt(target, 0, 0, client.right, client.bottom, canvas_.dc(), 0, 0, SRCCOPY);
    }
    EndPaint(window_, &paint);
}

void MainWindow::drawNavigation()
{
    const Theme& theme = app_.theme;
    const int bottom = canvas_.height();
    canvas_.box({0, 0, px(SideWidth), bottom}, 0, theme.side);

    // The emblem: three streams.
    for (int i = 0; i < 3; i++)
    {
        std::vector<Point> wave;
        for (int x = 0; x <= 26; x += 2)
            wave.push_back({static_cast<float>(px(20 + x)), px(25 + i * 7) + px(3) * std::sin(x / 26.f * 6.283f + i * .9f)});
        canvas_.path(wave, static_cast<float>(px(3)), mix(theme.accent, theme.warm, i * .5));
    }
    canvas_.text(AppName, area(58, 18, SideWidth, 48), fonts_.medium, theme.text);

    struct Item { const wchar_t *icon, *name; };
    constexpr Item Items[] = {{L"\uE9D9", L"Overview"}, {L"\uE9CA", L"Cooling"}, {L"\uE790", L"Lights"}, {L"\uE7F4", L"Screen"},
                              {L"\uE8FD", L"Profiles"}, {L"\uE950", L"Computer"}, {L"\uE713", L"Settings"}};
    for (int i = 0; i < static_cast<int>(Page::Count); i++)
    {
        const RECT row = area(10, 72 + i * 42, SideWidth - 10, 108 + i * 42);
        const bool selected = page_ == static_cast<Page>(i);
        const bool hovered = zone(row, [this, i] {
            finishRename(true);
            page_ = static_cast<Page>(i);
            app_.updateWatch();
        });
        if (selected || hovered) canvas_.box(row, static_cast<float>(px(6)), selected ? theme.control : theme.panel);
        if (selected) canvas_.box({row.left, row.top + px(9), row.left + px(3), row.bottom - px(9)}, static_cast<float>(px(2)), theme.accent);
        canvas_.text(Items[i].icon, {row.left + px(14), row.top, row.left + px(38), row.bottom}, fonts_.icons, selected ? theme.accent : theme.dim);
        canvas_.text(Items[i].name, {row.left + px(44), row.top, row.right, row.bottom}, selected ? fonts_.strong : fonts_.text, theme.text);
    }

    const KrakenState state = app_.engine.krakenState();
    const wchar_t* const texts[] = {L"Looking for the Kraken…", L"Kraken Z connected", L"Kraken not found", L"The Kraken is in use"};
    const RECT status{px(20), bottom - px(58), px(SideWidth - 8), bottom - px(36)};
    canvas_.disc({static_cast<float>(px(24)), static_cast<float>(bottom - px(47))}, static_cast<float>(px(4)), state == KrakenState::Connected ? theme.accent : theme.warm);
    canvas_.text(texts[static_cast<int>(state)], {status.left + px(14), status.top, status.right, status.bottom}, fonts_.caption, theme.text);
    const std::wstring detail = state == KrakenState::Busy ? L"Close NZXT CAM" : state == KrakenState::Connected ? L"Firmware " + app_.engine.firmware() : L"";
    canvas_.text(detail, {status.left + px(14), status.top + px(18), status.right, status.bottom + px(18)}, fonts_.caption, theme.dim);
}

void MainWindow::drawSummary(RECT page)
{
    const Theme& theme = app_.theme;
    const RECT chip{page.right - px(220), page.top + px(2), page.right, page.top + px(32)};
    button(chip, L"Profile: " + app_.profile().name, [this, chip] {
        std::vector<std::wstring> names;
        for (const Profile& profile : app_.settings.profiles) names.push_back(profile.name);
        POINT at{chip.left, chip.bottom};
        ClientToScreen(window_, &at);
        if (const int chosen = app_.menu(window_, at, names, [this](int i) { return i == app_.currentProfile(); }); chosen >= 0) app_.selectProfile(chosen);
    });
    title(page, L"Overview");

    const ULONGLONG now = GetTickCount64();
    if (drives_.empty() || now - drivesAt_ > 30'000)
    {
        drives_ = readDrives();
        drivesAt_ = now;
    }
    const int driveRows = (static_cast<int>(drives_.size()) + 3) / 4;
    const RECT disks{page.left, page.bottom - px(34 + driveRows * 40), page.right, page.bottom};
    const int cardHeight = (disks.top - page.top - px(Gap) * 2) / 2;
    const auto card = [&](int index) {
        const RECT row{page.left, page.top + (index / 3) * (cardHeight + px(Gap)), page.right, page.top + (index / 3) * (cardHeight + px(Gap)) + cardHeight};
        const RECT whole = column(row, index % 3, 3, px(Gap));
        panel(whole);
        return inset(whole, px(14));
    };
    const auto heading = [&](const RECT& area, const wchar_t* name, const std::wstring& detail) {
        canvas_.text(name, {area.left, area.top, area.right, area.top + px(18)}, fonts_.strong, theme.dim);
        canvas_.text(detail, {area.left, area.top, area.right, area.top + px(18)}, fonts_.caption, theme.dim, DT_RIGHT | DT_VCENTER);
    };
    const auto line = [&](const RECT& area, int top, const std::wstring& left, const std::wstring& right) {
        canvas_.text(left, {area.left, area.top + px(top), area.right, area.top + px(top + 18)}, fonts_.caption, theme.dim);
        canvas_.text(right, {area.left, area.top + px(top), area.right, area.top + px(top + 18)}, fonts_.caption, theme.text, DT_RIGHT | DT_VCENTER);
    };
    const auto chart = [&](const RECT& area, int top) { return RECT{area.left, area.top + px(top), area.right, area.bottom}; };

    RECT box = card(0);
    heading(box, L"CPU", value(Metric::CpuClock));
    hero({box.left, box.top + px(20), box.right, box.top + px(66)}, Metric::CpuTemp);
    if (std::isnan(readings_[Metric::CpuTemp]) && !sensorDriver_)
        canvas_.text(L"PawnIO driver missing", {box.left + px(60), box.top + px(30), box.right, box.top + px(66)}, fonts_.caption, theme.warm, DT_RIGHT | DT_VCENTER);
    line(box, 70, L"Load", value(Metric::CpuLoad));
    history(chart(box, 94), Metric::CpuLoad);

    box = card(1);
    heading(box, L"GPU", value(Metric::GpuClock));
    hero({box.left, box.top + px(20), box.right, box.top + px(66)}, Metric::GpuTemp);
    canvas_.text(value(Metric::GpuFan), {box.left, box.top + px(26), box.right, box.top + px(44)}, fonts_.caption, theme.dim, DT_RIGHT | DT_VCENTER);
    canvas_.text(L"Power " + value(Metric::GpuPower), {box.left, box.top + px(44), box.right, box.top + px(62)}, fonts_.caption, theme.dim, DT_RIGHT | DT_VCENTER);
    line(box, 70, L"Load", value(Metric::GpuLoad));
    history(chart(box, 94), Metric::GpuLoad);

    box = card(2);
    heading(box, L"Memory", showBytes(readings_.memoryUsed) + L" of " + showBytes(readings_.memoryTotal));
    hero({box.left, box.top + px(20), box.right, box.top + px(66)}, Metric::MemoryLoad);
    line(box, 70, L"Video memory", showBytes(readings_.gpuMemoryUsed) + L" of " + showBytes(readings_.gpuMemoryTotal));
    history(chart(box, 94), Metric::MemoryLoad);

    box = card(3);
    heading(box, L"Liquid", L"");
    hero({box.left, box.top + px(20), box.right, box.top + px(66)}, Metric::LiquidTemp);
    line(box, 70, L"Last minute", format(L"alert at %.0f", app_.settings.fahrenheit ? app_.settings.alertAt * 1.8 + 32 : app_.settings.alertAt) + (app_.settings.fahrenheit ? L" °F" : L" °C"));
    history(chart(box, 94), Metric::LiquidTemp);

    box = card(4);
    heading(box, L"Kraken", L"");
    const auto spin = [&](int top, const wchar_t* name, Metric metric, int duty) {
        const bool known = !std::isnan(readings_[metric]);
        canvas_.text(name, {box.left, box.top + px(top), box.right, box.top + px(top + 20)}, fonts_.text, theme.text);
        canvas_.text(value(metric), {box.left, box.top + px(top), box.right, box.top + px(top + 20)}, fonts_.strong, theme.text, DT_RIGHT | DT_VCENTER);
        meter({box.left, box.top + px(top + 25), box.right, box.top + px(top + 31)}, known ? duty / 100.0 : 0);
        canvas_.text(known ? format(L"%d%% power", duty) : L"No reading", {box.left, box.top + px(top + 34), box.right, box.top + px(top + 52)}, fonts_.caption, theme.dim);
    };
    spin(26, L"Pump", Metric::PumpSpeed, readings_.pumpDuty);
    spin(88, L"Fans", Metric::FanSpeed, readings_.fanDuty);

    box = card(5);
    heading(box, L"Network", L"");
    line(box, 26, L"Download", value(Metric::Download));
    history({box.left, box.top + px(48), box.right, (box.top + px(48) + box.bottom) / 2 - px(10)}, Metric::Download);
    const int middle = (box.top + px(48) + box.bottom) / 2 - px(4);
    canvas_.text(L"Upload", {box.left, middle, box.right, middle + px(18)}, fonts_.caption, theme.dim);
    canvas_.text(value(Metric::Upload), {box.left, middle, box.right, middle + px(18)}, fonts_.caption, theme.text, DT_RIGHT | DT_VCENTER);
    history({box.left, middle + px(22), box.right, box.bottom}, Metric::Upload);

    panel(disks);
    canvas_.text(L"Disks", {disks.left + px(14), disks.top + px(8), disks.right, disks.top + px(26)}, fonts_.strong, theme.dim);
    for (size_t i = 0; i < drives_.size(); i++)
    {
        const int top = disks.top + px(28 + static_cast<int>(i / 4) * 40);
        const RECT cell = column({disks.left + px(14), top, disks.right - px(14), top + px(36)}, static_cast<int>(i % 4), 4, px(20));
        canvas_.text(drives_[i].name, {cell.left, cell.top, cell.right, cell.top + px(18)}, fonts_.caption, theme.text);
        canvas_.text(showBytes(drives_[i].total - drives_[i].used) + L" free", {cell.left, cell.top, cell.right, cell.top + px(18)}, fonts_.caption, theme.dim, DT_RIGHT | DT_VCENTER);
        meter({cell.left, cell.top + px(22), cell.right, cell.top + px(27)}, drives_[i].used / std::max(1.0, drives_[i].total));
    }
}

void MainWindow::drawCooling(RECT page)
{
    title(page, L"Cooling", L"Drag the points to make your own curve. With the liquid at 59 °C, everything always runs at 100%.");
    drawChannel(column(page, 0, 2, px(Gap)), true);
    drawChannel(column(page, 1, 2, px(Gap)), false);
}

void MainWindow::drawChannel(RECT box, bool pump)
{
    const Theme& theme = app_.theme;
    ChannelCooling& cooling = pump ? app_.profile().pump : app_.profile().fan;
    panel(box);
    box = inset(box, px(16));
    const Metric speed = pump ? Metric::PumpSpeed : Metric::FanSpeed;
    canvas_.text(pump ? L"Pump" : L"Fans", {box.left, box.top, box.right, box.top + px(28)}, fonts_.medium, theme.text);
    const std::wstring now = std::isnan(readings_[speed]) ? L"No reading" : value(speed) + format(L" · %d%%", pump ? readings_.pumpDuty : readings_.fanDuty);
    canvas_.text(now, {box.left, box.top, box.right, box.top + px(28)}, fonts_.text, theme.dim, DT_RIGHT | DT_VCENTER);
    box.top += px(40);

    segments({box.left, box.top, box.right, box.top + px(34)}, {std::begin(PresetNames), std::end(PresetNames)}, static_cast<int>(cooling.preset), [this, &cooling, pump](int i) {
        // Switching to "Custom" starts from the curve that was being used.
        if (static_cast<Preset>(i) == Preset::Custom && cooling.preset != Preset::Custom && cooling.custom == DefaultCustomCurve) cooling.custom = activeCurve(cooling, pump);
        cooling.preset = static_cast<Preset>(i);
        app_.changed();
    });
    box.top += px(46);
    const bool fixed = cooling.preset == Preset::Fixed;
    canvas_.text(L"Follow", {box.left, box.top, box.left + px(60), box.top + px(34)}, fonts_.text, fixed ? theme.dim : theme.text);
    segments({box.left + px(60), box.top, box.right, box.top + px(34)}, {std::begin(SourceNames), std::end(SourceNames)}, static_cast<int>(cooling.source), [this, &cooling](int i) {
        cooling.source = static_cast<Source>(i);
        app_.changed();
    }, !fixed);
    box.top += px(50);

    if (fixed)
        slider({box.left, box.top, box.right, box.top + px(48)}, L"Power", format(L"%d%%", cooling.fixedDuty), cooling.fixedDuty, pump ? 20 : 0, 100, [this, &cooling](int duty) {
            cooling.fixedDuty = duty;
            app_.changed();
        });
    else drawCurve(box, cooling, pump);
}

void MainWindow::drawCurve(RECT plot, ChannelCooling& cooling, bool pump)
{
    const Theme& theme = app_.theme;
    plot.left += px(34);
    plot.right -= px(8);
    plot.bottom -= px(40);
    plot.top += px(8);
    const int last = cooling.source == Source::Liquid ? 8 : CurvePoints - 1; // up to 60 °C with the liquid, 100 °C with the chips
    const double lastTemperature = CurveFirst + last * CurveStep;
    const auto xOf = [=](double temperature) { return static_cast<float>(plot.left + (plot.right - plot.left) * (temperature - CurveFirst) / (lastTemperature - CurveFirst)); };
    const auto yOf = [=](double duty) { return static_cast<float>(plot.bottom - (plot.bottom - plot.top) * duty / 100); };

    for (int duty = 0; duty <= 100; duty += 25)
    {
        const int y = static_cast<int>(yOf(duty));
        canvas_.box({plot.left, y, plot.right, y + 1}, 0, theme.line);
        canvas_.text(std::to_wstring(duty), {plot.left - px(34), y - px(9), plot.left - px(8), y + px(9)}, fonts_.caption, theme.dim, DT_RIGHT | DT_VCENTER);
    }
    const int every = last > 8 ? 4 : 2;
    for (int i = 0; i <= last; i += every)
    {
        const int x = static_cast<int>(xOf(CurveFirst + i * CurveStep));
        canvas_.text(std::to_wstring(CurveFirst + i * CurveStep), {x - px(20), plot.bottom + px(4), x + px(20), plot.bottom + px(20)}, fonts_.caption, theme.dim, DT_CENTER | DT_VCENTER);
    }
    canvas_.text(std::wstring(L"Power (%) by °C of ") + (cooling.source == Source::Liquid ? L"liquid" : SourceNames[static_cast<int>(cooling.source)]),
                 {plot.left, plot.bottom + px(20), plot.right, plot.bottom + px(40)}, fonts_.caption, theme.dim, DT_CENTER | DT_VCENTER);

    const Curve curve = activeCurve(cooling, pump);
    std::vector<Point> points;
    for (int i = 0; i <= last; i++) points.push_back({xOf(CurveFirst + i * CurveStep), yOf(curve[i])});
    canvas_.wash(points, static_cast<float>(plot.bottom), theme.accent, .1f);

    const Metric metric = cooling.source == Source::Liquid ? Metric::LiquidTemp : cooling.source == Source::Cpu ? Metric::CpuTemp : Metric::GpuTemp;
    if (const double temperature = readings_[metric]; !std::isnan(temperature))
    {
        const float x = xOf(std::clamp<double>(temperature, CurveFirst, lastTemperature));
        for (float y = static_cast<float>(plot.top); y < plot.bottom; y += px(10)) canvas_.line({x, y}, {x, std::min<float>(y + px(6), static_cast<float>(plot.bottom))}, 1.5f, theme.dim);
        const std::wstring label = L"Now " + value(metric);
        const int width = canvas_.measure(label, fonts_.caption).cx;
        const int left = x + width + px(8) > plot.right ? static_cast<int>(x) - width - px(6) : static_cast<int>(x) + px(6);
        canvas_.text(label, {left, plot.top - px(4), left + width + px(4), plot.top + px(14)}, fonts_.caption, theme.text);
    }
    canvas_.path(points, static_cast<float>(px(2)), theme.accent);

    const int minimum = pump ? 20 : 0;
    const auto setPoint = [this, &cooling, pump, minimum](int index, int duty) {
        if (cooling.preset != Preset::Custom)
        {
            cooling.custom = activeCurve(cooling, pump);
            cooling.preset = Preset::Custom;
        }
        // More heat must never give less power: the other points move along.
        cooling.custom[index] = static_cast<uint8_t>(std::clamp(duty, minimum, 100));
        for (int i = 0; i < CurvePoints; i++)
            cooling.custom[i] = i < index ? std::min(cooling.custom[i], cooling.custom[index]) : std::max(cooling.custom[i], cooling.custom[index]);
        app_.changed();
    };
    for (int i = 0; i <= last; i++)
    {
        const int half = std::max(px(9), static_cast<int>(plot.right - plot.left) / last / 2);
        const RECT hit{static_cast<int>(points[i].x) - half, plot.top - px(8), static_cast<int>(points[i].x) + half, plot.bottom + px(4)};
        const int index = static_cast<int>(zones_.size());
        const bool hovered = zone(hit, {}, [=](POINT at) { setPoint(i, static_cast<int>(std::lround((plot.bottom - at.y) * 100.0 / (plot.bottom - plot.top)))); },
                                  [=](int by) { setPoint(i, curve[i] + by * 5); });
        canvas_.disc(points[i], static_cast<float>(px(hovered ? 8 : 6)), theme.panel);
        canvas_.disc(points[i], static_cast<float>(px(hovered ? 6 : 4)), theme.accent);
        if (!hovered && !(focusVisible_ && focus_ == index)) continue;
        const std::wstring label = format(L"%d °C · %d%%", CurveFirst + i * CurveStep, curve[i]);
        const int width = canvas_.measure(label, fonts_.caption).cx + px(12);
        const int left = std::clamp(static_cast<int>(points[i].x) - width / 2, static_cast<int>(plot.left), static_cast<int>(plot.right) - width);
        const int top = static_cast<int>(points[i].y) + (points[i].y - px(34) < plot.top ? px(12) : -px(32));
        canvas_.box({left, top, left + width, top + px(20)}, static_cast<float>(px(4)), theme.hover);
        canvas_.text(label, {left, top, left + width, top + px(20)}, fonts_.caption, theme.text, DT_CENTER | DT_VCENTER);
    }
}

void MainWindow::drawLights(RECT page)
{
    const Theme& theme = app_.theme;
    Light& light = app_.profile().light;
    const int accessories = app_.engine.accessories();
    title(page, L"Lights", app_.engine.krakenState() != KrakenState::Connected ? L"They apply to the Kraken's light connector."
                          : accessories ? format(L"Connected to the Kraken: %d %s.", accessories, accessories == 1 ? L"accessory" : L"accessories")
                                        : L"The Kraken does not detect any lights connected to its cable.");
    const RECT left{page.left, page.top, page.left + (page.right - page.left) * 55 / 100, page.bottom}, right{left.right + px(Gap), page.top, page.right, page.bottom};
    panel(left);
    panel(right);

    RECT box = inset(left, px(16));
    canvas_.text(L"Effect", {box.left, box.top, box.right, box.top + px(22)}, fonts_.strong, theme.dim);
    box.top += px(32);
    const bool choose = light.on && !light.byTemperature;
    for (int i = 0; i < LightEffectCount; i++)
    {
        const int top = box.top + (i / 2) * px(42);
        button(column({box.left, top, box.right, top + px(34)}, i % 2, 2, px(8)), LightEffects[i].name, [this, &light, i] {
            light.effect = i;
            app_.changed();
        }, choose && light.effect == i, choose);
    }

    box = inset(right, px(16));
    toggle({box.left, box.top, box.right, box.top + px(28)}, L"Lights on", light.on, [this, &light](bool on) {
        light.on = on;
        app_.changed();
    });
    toggle({box.left, box.top + px(38), box.right, box.top + px(66)}, L"Color follows the liquid temperature", light.byTemperature, [this, &light](bool on) {
        light.byTemperature = on;
        if (on && light.colors.size() < 2) light.colors.push_back(RGB(217, 130, 43));
        app_.changed();
    });
    box.top += px(88);
    const LightEffect& effect = LightEffects[light.effect];
    const int most = light.byTemperature ? 2 : effect.maxColors;
    canvas_.text(most == 0 ? L"This effect brings its own colors" : light.byTemperature ? L"From 25 °C to 45 °C" : most == 1 ? L"Color" : L"Colors",
                 {box.left, box.top, box.right, box.top + px(22)}, fonts_.strong, theme.dim);
    box.top += px(30);
    const int shown = std::min<int>(most, static_cast<int>(light.colors.size()));
    for (int i = 0; i < shown; i++)
        swatch({box.left + (i % 6) * px(46), box.top + (i / 6) * px(46), box.left + (i % 6) * px(46) + px(38), box.top + (i / 6) * px(46) + px(38)}, light.colors[i]);
    if (most > 1 && !light.byTemperature)
    {
        const int top = box.top + px(100);
        button({box.left, top, box.left + px(90), top + px(30)}, L"Add", [this, &light] {
            light.colors.push_back(light.colors.back());
            app_.changed();
        }, false, static_cast<int>(light.colors.size()) < most);
        button({box.left + px(98), top, box.left + px(188), top + px(30)}, L"Remove", [this, &light] {
            light.colors.pop_back();
            app_.changed();
        }, false, static_cast<int>(light.colors.size()) > std::max(1, effect.minColors));
    }
    box.top += px(150);
    if (light.byTemperature) return;
    if (effect.speedScale)
    {
        const wchar_t* const speeds[] = {L"Very slow", L"Slow", L"Normal", L"Fast", L"Very fast"};
        slider({box.left, box.top, box.right, box.top + px(48)}, L"Speed", speeds[light.speed], light.speed, 0, 4, [this, &light](int speed) {
            light.speed = speed;
            app_.changed();
        });
        box.top += px(60);
    }
    if (effect.hasDirection)
        toggle({box.left, box.top, box.right, box.top + px(28)}, L"Backward", light.backward, [this, &light](bool on) {
            light.backward = on;
            app_.changed();
        });
}

void MainWindow::drawPreview(RECT square)
{
    const Screen& screen = app_.profile().screen;
    const int size = square.right - square.left;
    if (!preview_.resize(size, size)) return;
    if (screen.mode == ScreenMode::Image)
    {
        if (thumbnailName_ != screen.image || thumbnail_.empty())
        {
            thumbnailName_ = screen.image;
            thumbnail_ = screen.image.empty() ? std::vector<BYTE>{} : readFile(thumbnailPath(screen.image));
        }
        preview_.fill(RGB(0, 0, 0));
        if (thumbnail_.size() == size_t{ThumbnailSize} * ThumbnailSize * 4)
        {
            BITMAPINFO info{};
            info.bmiHeader = {sizeof info.bmiHeader, ThumbnailSize, -ThumbnailSize, 1, 32, BI_RGB};
            SetStretchBltMode(preview_.dc(), HALFTONE);
            StretchDIBits(preview_.dc(), 0, 0, size, size, 0, 0, ThumbnailSize, ThumbnailSize, thumbnail_.data(), &info, DIB_RGB_COLORS, SRCCOPY);
        }
    }
    else
    {
        Screen shown = screen;
        if (shown.mode == ScreenMode::Liquid) shown.mode = ScreenMode::Single, shown.first = Metric::LiquidTemp;
        drawScreen(preview_, shown, readings_, app_.settings.fahrenheit);
    }

    // It is copied cropped to a circle, with the chosen brightness.
    const uint32_t* source = preview_.pixels();
    uint32_t* target = canvas_.pixels();
    const float radius = size / 2.f;
    canvas_.disc({square.left + radius, square.top + radius}, radius + px(6), app_.theme.control);
    const double light = .35 + .65 * screen.brightness / 100;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++)
        {
            const float cover = std::clamp(radius - std::hypot(x + .5f - radius, y + .5f - radius) + .5f, 0.f, 1.f);
            const int left = square.left + x, top = square.top + y;
            if (cover <= 0 || left < 0 || top < 0 || left >= canvas_.width() || top >= canvas_.height()) continue;
            uint32_t& pixel = target[size_t(top) * canvas_.width() + left];
            uint32_t result = 0;
            for (int shift = 0; shift < 24; shift += 8)
                result |= static_cast<uint32_t>((pixel >> shift & 255) * (1 - cover) + (source[y * size + x] >> shift & 255) * light * cover) << shift;
            pixel = result;
        }
}

void MainWindow::drawScreenPage(RECT page)
{
    const Theme& theme = app_.theme;
    Screen& screen = app_.profile().screen;
    title(page, L"Screen", L"What the pump's round screen shows.");
    const RECT left{page.left, page.top, page.left + px(300), page.bottom}, right{left.right + px(Gap), page.top, page.right, page.bottom};
    panel(left);
    panel(right);

    RECT box = inset(left, px(24));
    const int size = box.right - box.left;
    drawPreview({box.left, box.top + px(6), box.right, box.top + px(6) + size});
    canvas_.text(screen.mode == ScreenMode::Liquid ? L"The Kraken uses its own drawing; this one is approximate." : L"Preview",
                 {box.left, box.top + size + px(20), box.right, box.top + size + px(60)}, fonts_.caption, theme.dim, DT_CENTER | DT_WORDBREAK);

    box = inset(right, px(16));
    segments({box.left, box.top, box.right, box.top + px(34)}, {L"Liquid", L"One metric", L"Two metrics", L"Image or GIF"}, static_cast<int>(screen.mode), [this, &screen](int i) {
        screen.mode = static_cast<ScreenMode>(i);
        app_.changed();
        app_.updateWatch();
    });
    box.top += px(50);
    if (screen.mode == ScreenMode::Image)
    {
        canvas_.text(screen.image.empty() ? L"No image chosen yet." : screen.image, {box.left, box.top, box.right - px(130), box.top + px(32)}, fonts_.text, theme.text);
        button({box.right - px(120), box.top, box.right, box.top + px(32)}, L"Choose…", [this] { startHelper(format(L"--choose %llu", reinterpret_cast<ULONG_PTR>(app_.window()))); });
    }
    else if (screen.mode != ScreenMode::Liquid)
    {
        metricButton({box.left, box.top, box.right, box.top + px(32)}, screen.mode == ScreenMode::Dual ? L"Top" : L"Metric", screen.first);
        if (screen.mode == ScreenMode::Dual) metricButton({box.left, box.top + px(40), box.right, box.top + px(72)}, L"Bottom", screen.second);
        const wchar_t* const names[] = {L"Low", L"High", L"Text", L"Background"};
        COLORREF* const colors[] = {&screen.low, &screen.high, &screen.text, &screen.background};
        for (int i = 0; i < 4; i++)
        {
            const int x = box.left + i * px(80);
            swatch({x, box.top + px(90), x + px(38), box.top + px(128)}, *colors[i]);
            canvas_.text(names[i], {x, box.top + px(130), x + px(70), box.top + px(148)}, fonts_.caption, theme.dim);
        }
    }
    box.top += px(screen.mode == ScreenMode::Liquid ? 0 : screen.mode == ScreenMode::Image ? 52 : 172);
    slider({box.left, box.top, box.right, box.top + px(48)}, L"Brightness", format(L"%d%%", screen.brightness), screen.brightness, 0, 100, [this, &screen](int value) {
        screen.brightness = value;
        app_.changed();
    });
    box.top += px(64);
    canvas_.text(L"Rotation", {box.left, box.top, box.left + px(90), box.top + px(34)}, fonts_.text, theme.text);
    segments({box.left + px(90), box.top, box.right, box.top + px(34)}, {L"0°", L"90°", L"180°", L"270°"}, app_.settings.orientation, [this](int i) {
        app_.settings.orientation = i;
        app_.changed();
    });
}

void MainWindow::drawProfiles(RECT page)
{
    const Theme& theme = app_.theme;
    title(page, L"Profiles", L"Each profile stores cooling, lights and screen. It can activate by itself when a game or program opens.");
    auto& profiles = app_.settings.profiles;
    constexpr int MostProfiles = 7;
    for (int i = 0; i < static_cast<int>(profiles.size()); i++)
    {
        const RECT row{page.left, page.top + i * px(66), page.right, page.top + i * px(66) + px(58)};
        const bool active = i == app_.currentProfile();
        panel(row);
        if (active) canvas_.box({row.left, row.top + px(12), row.left + px(3), row.bottom - px(12)}, static_cast<float>(px(2)), theme.accent);
        const RECT name{row.left + px(16), row.top + px(8), row.left + px(290), row.top + px(30)};
        if (renaming_ != i) canvas_.text(profiles[i].name + (active ? app_.byProgram() ? L" · in use by the open program" : L" · in use" : L""), name, fonts_.strong, theme.text);
        std::wstring programs;
        for (const std::wstring& program : profiles[i].programs) programs += (programs.empty() ? L"With " : L", ") + program;
        canvas_.text(programs.empty() ? L"No programs" : programs, {name.left, row.top + px(30), name.right, row.top + px(50)}, fonts_.caption, theme.dim);

        const auto action = [&](int from, int to, const wchar_t* text, std::function<void()> click, bool enabled) {
            button({row.right - px(from), row.top + px(14), row.right - px(to), row.top + px(44)}, text, std::move(click), false, enabled);
        };
        action(422, 360, L"Use", [this, i] { app_.selectProfile(i); }, !active);
        action(352, 260, L"Programs", [this, i] { editPrograms(i); }, true);
        action(252, 170, L"Rename", [this, i, name] { startRename(i, name); }, true);
        action(162, 90, L"Duplicate", [this, i] {
            Profile copy = app_.settings.profiles[i];
            copy.name += L" (copy)";
            copy.programs.clear();
            app_.settings.profiles.push_back(std::move(copy));
            app_.changed();
        }, profiles.size() < MostProfiles);
        action(82, 14, L"Delete", [this, i] {
            const std::wstring question = L"Delete the profile \"" + app_.settings.profiles[i].name + L"\"?";
            if (MessageBoxW(window_, question.c_str(), AppName, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) app_.removeProfile(i);
        }, profiles.size() > 1);
    }
}

void MainWindow::drawComputer(RECT page)
{
    if (specs_.empty()) specs_ = readSpecs();
    title(page, L"Computer");
    const RECT box{page.left, page.top, page.right, std::min<LONG>(page.bottom, page.top + px(24) + static_cast<int>(specs_.size()) * px(34))};
    panel(box);
    int top = box.top + px(12);
    for (size_t i = 0; i < specs_.size() && top + px(34) <= page.bottom; i++, top += px(34))
    {
        if (i) canvas_.box({box.left + px(16), top, box.right - px(16), top + 1}, 0, app_.theme.line);
        canvas_.text(specs_[i].first, {box.left + px(16), top, box.left + px(170), top + px(34)}, fonts_.text, app_.theme.dim);
        canvas_.text(specs_[i].second, {box.left + px(170), top, box.right - px(16), top + px(34)}, fonts_.text, app_.theme.text);
    }
}

void MainWindow::drawOptions(RECT page)
{
    const Theme& theme = app_.theme;
    Settings& settings = app_.settings;
    title(page, L"Settings");
    const RECT left = column(page, 0, 2, px(Gap)), right = column(page, 1, 2, px(Gap));
    panel(left);
    panel(right);

    RECT box = inset(left, px(16));
    const auto next = [&](int height) {
        const RECT row{box.left, box.top, box.right, box.top + px(height)};
        box.top += px(height + 12);
        return row;
    };
    canvas_.text(L"General", next(22), fonts_.strong, theme.dim);
    toggle(next(28), L"Start with Windows", App::startsWithWindows(), [](bool on) { App::startWithWindows(on); });
    toggle(next(28), L"Temperatures in Fahrenheit", settings.fahrenheit, [this](bool on) {
        app_.settings.fahrenheit = on;
        app_.changed();
    });
    toggle(next(28), L"Alert if it overheats or the pump stops", settings.alerts, [this](bool on) {
        app_.settings.alerts = on;
        app_.changed();
    });
    if (settings.alerts)
        slider(next(48), L"Alert from", showText(Metric::LiquidTemp, settings.alertAt, settings.fahrenheit), settings.alertAt, 35, 59, [this](int at) {
            app_.settings.alertAt = at;
            app_.changed();
        });

    box = inset(right, px(16));
    canvas_.text(L"Mini mode", next(22), fonts_.strong, theme.dim);
    MiniSettings& mini = settings.mini;
    const auto option = [&](const wchar_t* text, bool MiniSettings::*member) {
        toggle(next(28), text, mini.*member, [this, member](bool on) {
            app_.settings.mini.*member = on;
            app_.changed();
        });
    };
    toggle(next(28), L"Show", mini.visible, [this](bool on) { app_.showMini(on); });
    option(L"Show or hide with Ctrl+M", &MiniSettings::hotkey);
    option(L"Always on top", &MiniSettings::onTop);
    option(L"Vertical", &MiniSettings::vertical);
    slider(next(48), L"Opacity", format(L"%d%%", mini.opacity), mini.opacity, 30, 100, [this](int value) {
        app_.settings.mini.opacity = value;
        app_.changed();
    });
    canvas_.text(L"Metrics", next(20), fonts_.strong, theme.dim);
    const wchar_t* const names[MetricCount] = {L"Liquid", L"Pump", L"Fans", L"CPU °C", L"CPU %", L"CPU MHz", L"GPU °C", L"GPU %", L"GPU MHz", L"GPU fan", L"GPU power", L"RAM", L"Download", L"Upload"};
    for (int i = 0; i < MetricCount; i++)
    {
        const int top = box.top + (i / 4) * px(34);
        if (top + px(28) > page.bottom - px(8)) break;
        const MetricSet flag = 1u << i;
        button(column({box.left, top, box.right, top + px(28)}, i % 4, 4, px(6)), names[i], [this, flag] {
            MetricSet& metrics = app_.settings.mini.metrics;
            if ((metrics ^ flag) == 0) return; // at least one
            metrics ^= flag;
            app_.changed();
            app_.updateWatch();
        }, (mini.metrics & flag) != 0);
    }
}

// ---------------------------------------------------------------- Profiles: name and programs

void MainWindow::startRename(int profile, const RECT& area)
{
    finishRename(true);
    renaming_ = profile;
    nameEdit_ = CreateWindowExW(0, L"EDIT", app_.settings.profiles[profile].name.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, area.left, area.top, area.right - area.left,
                                area.bottom - area.top, window_, nullptr, app_.instance(), nullptr);
    SetWindowLongPtrW(nameEdit_, GWLP_USERDATA, SetWindowLongPtrW(nameEdit_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(nameProc)));
    SendMessageW(nameEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_.strong), TRUE);
    SendMessageW(nameEdit_, EM_LIMITTEXT, 40, 0);
    SendMessageW(nameEdit_, EM_SETSEL, 0, -1);
    SetFocus(nameEdit_);
}

LRESULT CALLBACK MainWindow::nameProc(HWND edit, UINT message, WPARAM wParam, LPARAM lParam)
{
    const auto original = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(edit, GWLP_USERDATA));
    const HWND parent = GetParent(edit);
    // A separate message reports it: the field cannot be destroyed while it is handling one of its own.
    if (message == WM_KEYDOWN && (wParam == VK_RETURN || wParam == VK_ESCAPE))
    {
        PostMessageW(parent, WM_APP, wParam == VK_RETURN, 0);
        return 0;
    }
    if (message == WM_CHAR && (wParam == VK_RETURN || wParam == VK_ESCAPE)) return 0;
    if (message == WM_KILLFOCUS) PostMessageW(parent, WM_APP, TRUE, 0);
    return CallWindowProcW(original, edit, message, wParam, lParam);
}

void MainWindow::finishRename(bool accept)
{
    if (!nameEdit_) return;
    wchar_t text[64];
    std::wstring name(text, GetWindowTextW(nameEdit_, text, ARRAYSIZE(text)));
    const HWND edit = std::exchange(nameEdit_, nullptr);
    const int profile = std::exchange(renaming_, -1);
    DestroyWindow(edit);
    const size_t first = name.find_first_not_of(L' ');
    if (accept && first != std::wstring::npos && profile < static_cast<int>(app_.settings.profiles.size()))
    {
        app_.settings.profiles[profile].name = name.substr(first);
        app_.changed();
    }
    SetFocus(window_);
    refresh();
}

/// A menu with the programs already assigned and the ones with an open window, so nobody has to look for the .exe.
void MainWindow::editPrograms(int profile)
{
    std::vector<std::wstring> names = app_.settings.profiles[profile].programs;
    struct Search { std::vector<std::wstring>& names; } search{names};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& found = reinterpret_cast<Search*>(data)->names;
        if (!IsWindowVisible(window) || !GetWindowTextLengthW(window) || GetWindow(window, GW_OWNER)) return TRUE;
        DWORD id = 0, size = MAX_PATH;
        GetWindowThreadProcessId(window, &id);
        const Handle process = own(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id));
        wchar_t path[MAX_PATH];
        if (id == GetCurrentProcessId() || !process || !QueryFullProcessImageNameW(process.get(), 0, path, &size)) return TRUE;
        const std::wstring name = lower(fileName(path));
        if (name != L"explorer.exe" && name != L"applicationframehost.exe" && std::find(found.begin(), found.end(), name) == found.end() && found.size() < 30) found.push_back(name);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    POINT at;
    GetCursorPos(&at);
    if (names.empty()) names.push_back(L"(no programs open)");
    auto& programs = app_.settings.profiles[profile].programs;
    const auto position = [&](int i) { return std::find(programs.begin(), programs.end(), names[i]); };
    const int chosen = app_.menu(window_, at, names, [&](int i) { return position(i) != programs.end(); });
    if (chosen < 0 || names[chosen].front() == L'(') return;
    if (const auto found = position(chosen); found != programs.end()) programs.erase(found);
    else
    {
        for (Profile& other : app_.settings.profiles) std::erase(other.programs, names[chosen]); // a program activates a single profile
        app_.settings.profiles[profile].programs.push_back(names[chosen]);
    }
    app_.changed();
}

// ---------------------------------------------------------------- Mouse, keyboard and messages

void MainWindow::press(POINT point)
{
    focusVisible_ = false;
    SetFocus(window_);
    for (int i = static_cast<int>(zones_.size()) - 1; i >= 0; i--)
        if (contains(zones_[i].area, point))
        {
            pressed_ = focus_ = i;
            SetCapture(window_);
            if (const auto drag = zones_[i].drag) drag(point);
            break;
        }
    refresh();
}

void MainWindow::release(POINT point)
{
    if (pressed_ < 0) return;
    const int index = std::exchange(pressed_, -1);
    ReleaseCapture();
    if (index < static_cast<int>(zones_.size()) && contains(zones_[index].area, point))
        if (const auto click = zones_[index].click) click(); // copy: the action may change the list
    refresh();
}

void MainWindow::focusNext(int direction)
{
    if (zones_.empty()) return;
    const int count = static_cast<int>(zones_.size());
    focus_ = focus_ < 0 ? (direction > 0 ? 0 : count - 1) : (focus_ + direction + count) % count;
    focusVisible_ = true;
    refresh();
}

LRESULT CALLBACK MainWindow::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<MainWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT MainWindow::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message)
    {
    case WM_PAINT: paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN: press(point); return 0;
    case WM_LBUTTONUP: release(point); return 0;
    case WM_CAPTURECHANGED: pressed_ = -1; return 0;
    case WM_MOUSEMOVE:
    {
        mouse_ = point;
        TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, window_, 0};
        TrackMouseEvent(&track);
        if (pressed_ >= 0 && pressed_ < static_cast<int>(zones_.size()))
            if (const auto drag = zones_[pressed_].drag) drag(point);
        refresh();
        return 0;
    }
    case WM_MOUSELEAVE:
        mouse_ = {-1, -1};
        refresh();
        return 0;
    case WM_KEYDOWN:
    {
        const bool valid = focus_ >= 0 && focus_ < static_cast<int>(zones_.size());
        if (wParam == VK_TAB) focusNext(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
        else if ((wParam == VK_RETURN || wParam == VK_SPACE) && valid && focusVisible_)
        {
            if (const auto click = zones_[focus_].click) click();
        }
        else if ((wParam == VK_LEFT || wParam == VK_DOWN || wParam == VK_RIGHT || wParam == VK_UP) && valid)
        {
            if (const auto step = zones_[focus_].step) step(wParam == VK_RIGHT || wParam == VK_UP ? 1 : -1);
        }
        refresh();
        return 0;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(wParam), app_.theme.text);
        SetBkColor(reinterpret_cast<HDC>(wParam), app_.theme.control);
        SetDCBrushColor(reinterpret_cast<HDC>(wParam), app_.theme.control);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    case WM_APP: finishRename(wParam != 0); return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {px(MinimumWidth), px(MinimumHeight)};
        return 0;
    case WM_SIZE:
        finishRename(true);
        app_.updateWatch();
        refresh();
        return 0;
    case WM_DPICHANGED:
    {
        dpi_ = HIWORD(wParam);
        createFonts();
        const auto place = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window_, nullptr, place->left, place->top, place->right - place->left, place->bottom - place->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_CLOSE:
        finishRename(true);
        DestroyWindow(window_);
        return 0;
    case WM_DESTROY:
    {
        WINDOWPLACEMENT placement{sizeof placement};
        if (GetWindowPlacement(window_, &placement)) app_.settings.window = placement.rcNormalPosition;
        window_ = nullptr;
        nameEdit_ = nullptr;
        renaming_ = pressed_ = focus_ = -1;
        focusVisible_ = false;
        deleteFonts();
        canvas_.release();
        preview_.release();
        zones_ = {};
        drives_ = {};
        specs_ = {};
        thumbnail_ = {};
        thumbnailName_.clear();
        for (auto& values : history_) values = {};
        app_.changed();
        app_.updateWatch();
        HeapCompact(GetProcessHeap(), 0);
        return 0;
    }
    default: return DefWindowProcW(window_, message, wParam, lParam);
    }
}
