#include "settings.h"
#include "common.h"

#include <algorithm>
#include <map>
#include <sstream>

namespace
{
std::wstring settingsPath() { return dataFolder() + L"\\flowrate.ini"; }

std::wstring widen(const std::string& text)
{
    std::wstring wide(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size()));
    return wide;
}

std::string narrow(const std::wstring& text)
{
    std::string utf8(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), static_cast<int>(utf8.size()), nullptr, nullptr);
    return utf8;
}

std::vector<std::wstring> split(const std::wstring& text, wchar_t separator)
{
    std::vector<std::wstring> parts;
    std::wistringstream stream(text);
    for (std::wstring part; std::getline(stream, part, separator);)
        if (!part.empty()) parts.push_back(part);
    return parts;
}

/// A section of the file. Whatever is missing or wrong leaves the value that was there.
struct Section
{
    std::map<std::wstring, std::wstring> values;

    void text(const wchar_t* key, std::wstring& target) const
    {
        if (const auto found = values.find(key); found != values.end()) target = found->second;
    }
    std::vector<int> numbers(const wchar_t* key) const
    {
        std::wstring list;
        text(key, list);
        std::vector<int> result;
        for (const std::wstring& part : split(list, L',')) result.push_back(_wtoi(part.c_str()));
        return result;
    }
    void number(const wchar_t* key, int& target, int low, int high) const
    {
        if (const auto list = numbers(key); !list.empty()) target = std::clamp(list[0], low, high);
    }
    void flag(const wchar_t* key, bool& target) const
    {
        int value = target;
        number(key, value, 0, 1);
        target = value != 0;
    }
    template <class T> void choice(const wchar_t* key, T& target, T last) const
    {
        int value = static_cast<int>(target);
        number(key, value, 0, static_cast<int>(last));
        target = static_cast<T>(value);
    }
    /// Colors as on the web: RRGGBB.
    std::vector<COLORREF> colors(const wchar_t* key) const
    {
        std::wstring list;
        text(key, list);
        std::vector<COLORREF> result;
        for (const std::wstring& part : split(list, L','))
        {
            const unsigned long value = wcstoul(part.c_str(), nullptr, 16);
            result.push_back(RGB(value >> 16 & 255, value >> 8 & 255, value & 255));
        }
        return result;
    }
};

std::wstring colorText(COLORREF color) { return format(L"%02X%02X%02X", GetRValue(color), GetGValue(color), GetBValue(color)); }

template <class List, class Convert> std::wstring join(const List& list, wchar_t separator, Convert convert)
{
    std::wstring text;
    for (const auto& item : list) text += (text.empty() ? L"" : std::wstring(1, separator)) + convert(item);
    return text;
}

std::wstring singleLine(std::wstring text)
{
    std::replace_if(text.begin(), text.end(), [](wchar_t c) { return c < L' '; }, L' ');
    return text;
}

void loadCooling(const Section& section, const std::wstring& name, ChannelCooling& cooling)
{
    section.choice((name + L"Mode").c_str(), cooling.preset, Preset::Custom);
    section.choice((name + L"Source").c_str(), cooling.source, Source::Gpu);
    section.number((name + L"Fixed").c_str(), cooling.fixedDuty, 0, 100);
    if (const auto points = section.numbers((name + L"Curve").c_str()); points.size() == CurvePoints)
        std::transform(points.begin(), points.end(), cooling.custom.begin(), [](int duty) { return static_cast<uint8_t>(std::clamp(duty, 0, 100)); });
}

std::wstring saveCooling(const std::wstring& name, const ChannelCooling& cooling)
{
    return name + format(L"Mode=%d\n", static_cast<int>(cooling.preset)) + name + format(L"Source=%d\n", static_cast<int>(cooling.source)) + name +
           format(L"Fixed=%d\n", cooling.fixedDuty) + name + L"Curve=" + join(cooling.custom, L',', [](uint8_t duty) { return std::to_wstring(duty); }) + L"\n";
}
} // namespace

Curve activeCurve(const ChannelCooling& cooling, bool pump)
{
    // The liquid moves between 25 and 45 °C and very slowly; the chips, between 35 and 90 °C and in jumps.
    constexpr Curve Presets[2][2][2] = {
        {{{25, 25, 30, 35, 45, 60, 80, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100},
          {25, 25, 25, 25, 25, 25, 30, 35, 40, 45, 50, 60, 70, 85, 100, 100, 100}},
         {{60, 60, 60, 60, 65, 75, 85, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100},
          {60, 60, 60, 60, 60, 60, 60, 65, 70, 75, 80, 85, 90, 100, 100, 100, 100}}},
        {{{50, 50, 55, 65, 80, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100},
          {50, 50, 50, 50, 50, 50, 55, 60, 65, 75, 85, 95, 100, 100, 100, 100, 100}},
         {{80, 80, 85, 90, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100},
          {80, 80, 80, 80, 80, 80, 85, 90, 95, 100, 100, 100, 100, 100, 100, 100, 100}}},
    };
    if (cooling.preset == Preset::Custom) return cooling.custom;
    if (cooling.preset != Preset::Fixed) return Presets[cooling.preset == Preset::Performance][pump][cooling.source != Source::Liquid];
    Curve flat;
    flat.fill(static_cast<uint8_t>(cooling.fixedDuty));
    return flat;
}

bool Settings::load()
{
    const std::vector<BYTE> data = readFile(settingsPath());
    if (data.empty()) return false;
    std::map<std::wstring, Section> sections;
    Section* section = nullptr;
    std::wistringstream lines(widen(std::string(data.begin(), data.end())));
    for (std::wstring line; std::getline(lines, line);)
    {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        const size_t equals = line.find(L'=');
        if (line.starts_with(L'[') && line.ends_with(L']')) section = &sections[line.substr(1, line.size() - 2)];
        else if (section && equals != std::wstring::npos) section->values[line.substr(0, equals)] = line.substr(equals + 1);
    }

    const Section& general = sections[L"general"];
    general.number(L"orientation", orientation, 0, 3);
    general.flag(L"fahrenheit", fahrenheit);
    general.flag(L"alerts", alerts);
    general.number(L"alertAt", alertAt, 35, 59);
    if (const auto area = general.numbers(L"window"); area.size() == 4) window = {area[0], area[1], area[2], area[3]};

    const Section& miniSection = sections[L"mini"];
    miniSection.flag(L"visible", mini.visible);
    miniSection.flag(L"vertical", mini.vertical);
    miniSection.flag(L"onTop", mini.onTop);
    miniSection.flag(L"hotkey", mini.hotkey);
    miniSection.number(L"opacity", mini.opacity, 30, 100);
    int metrics = static_cast<int>(mini.metrics);
    miniSection.number(L"metrics", metrics, 0, static_cast<int>(AllMetrics));
    if (metrics) mini.metrics = static_cast<MetricSet>(metrics);
    miniSection.number(L"x", mini.x, INT_MIN, INT_MAX);
    miniSection.number(L"y", mini.y, INT_MIN, INT_MAX);

    std::vector<Profile> loaded;
    for (int i = 0; sections.contains(format(L"profile %d", i)); i++)
    {
        const Section& source = sections[format(L"profile %d", i)];
        Profile profile;
        source.text(L"name", profile.name);
        std::wstring programs;
        source.text(L"programs", programs);
        profile.programs = split(programs, L'|');
        loadCooling(source, L"pump", profile.pump);
        loadCooling(source, L"fan", profile.fan);
        source.flag(L"light", profile.light.on);
        source.flag(L"lightByTemperature", profile.light.byTemperature);
        source.number(L"effect", profile.light.effect, 0, LightEffectCount - 1);
        source.number(L"speed", profile.light.speed, 0, 4);
        source.flag(L"backward", profile.light.backward);
        if (auto colors = source.colors(L"colors"); !colors.empty()) profile.light.colors = std::move(colors);
        source.choice(L"screen", profile.screen.mode, ScreenMode::Image);
        source.choice(L"metric1", profile.screen.first, static_cast<Metric>(MetricCount - 1));
        source.choice(L"metric2", profile.screen.second, static_cast<Metric>(MetricCount - 1));
        if (const auto colors = source.colors(L"screenColors"); colors.size() == 4)
            profile.screen.low = colors[0], profile.screen.high = colors[1], profile.screen.text = colors[2], profile.screen.background = colors[3];
        source.text(L"image", profile.screen.image);
        source.number(L"brightness", profile.screen.brightness, 0, 100);
        loaded.push_back(std::move(profile));
    }
    if (!loaded.empty()) profiles = std::move(loaded);
    general.number(L"profile", active, 0, static_cast<int>(profiles.size()) - 1);
    active = std::clamp(active, 0, static_cast<int>(profiles.size()) - 1);
    return true;
}

bool Settings::save() const
{
    std::wstring text = format(L"[general]\nprofile=%d\norientation=%d\nfahrenheit=%d\nalerts=%d\nalertAt=%d\nwindow=%ld,%ld,%ld,%ld\n", active,
                               orientation, fahrenheit, alerts, alertAt, window.left, window.top, window.right, window.bottom);
    text += format(L"\n[mini]\nvisible=%d\nvertical=%d\nonTop=%d\nhotkey=%d\nopacity=%d\nmetrics=%u\nx=%d\ny=%d\n", mini.visible, mini.vertical,
                   mini.onTop, mini.hotkey, mini.opacity, mini.metrics, mini.x, mini.y);
    for (size_t i = 0; i < profiles.size(); i++)
    {
        const Profile& profile = profiles[i];
        const Screen& screen = profile.screen;
        text += format(L"\n[profile %zu]\nname=", i) + singleLine(profile.name) + L"\nprograms=" +
                join(profile.programs, L'|', [](const std::wstring& name) { return name; }) + L"\n";
        text += saveCooling(L"pump", profile.pump) + saveCooling(L"fan", profile.fan);
        text += format(L"light=%d\nlightByTemperature=%d\neffect=%d\nspeed=%d\nbackward=%d\ncolors=", profile.light.on, profile.light.byTemperature,
                       profile.light.effect, profile.light.speed, profile.light.backward) +
                join(profile.light.colors, L',', colorText) + L"\n";
        text += format(L"screen=%d\nmetric1=%d\nmetric2=%d\nbrightness=%d\nimage=", static_cast<int>(screen.mode), static_cast<int>(screen.first),
                       static_cast<int>(screen.second), screen.brightness) +
                screen.image + L"\nscreenColors=" + join(std::vector{screen.low, screen.high, screen.text, screen.background}, L',', colorText) + L"\n";
    }
    const std::string utf8 = narrow(text);
    return writeFile(settingsPath(), utf8.data(), utf8.size());
}
