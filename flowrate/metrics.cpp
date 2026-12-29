#include "metrics.h"
#include "common.h"

#include <algorithm>

namespace
{
constexpr MetricInfo Infos[MetricCount] = {
    {L"Liquid temperature", L"Liquid", Unit::Celsius, 20, 60},
    {L"Pump speed", L"Pump", Unit::Rpm, 0, 3000},
    {L"Fan speed", L"Fans", Unit::Rpm, 0, 2000},
    {L"CPU temperature", L"CPU", Unit::Celsius, 20, 95},
    {L"CPU load", L"CPU", Unit::Percent, 0, 100},
    {L"CPU clock", L"CPU", Unit::Megahertz, 0, 5000},
    {L"GPU temperature", L"GPU", Unit::Celsius, 20, 95},
    {L"GPU load", L"GPU", Unit::Percent, 0, 100},
    {L"GPU clock", L"GPU", Unit::Megahertz, 0, 2200},
    {L"GPU fan", L"GPU fan", Unit::Rpm, 0, 3500},
    {L"GPU power", L"GPU power", Unit::Percent, 0, 100},
    {L"Memory", L"RAM", Unit::Percent, 0, 100},
    {L"Network download", L"Download", Unit::BytesPerSecond, 0, 125e6},
    {L"Network upload", L"Upload", Unit::BytesPerSecond, 0, 125e6},
};

std::wstring decimal(const wchar_t* pattern, double value)
{
    wchar_t mark[4] = L".";
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SDECIMAL, mark, ARRAYSIZE(mark));
    std::wstring text = format(pattern, value);
    std::replace(text.begin(), text.end(), L'.', mark[0]);
    return text;
}
} // namespace

const MetricInfo& info(Metric metric) { return Infos[static_cast<int>(metric)]; }

Shown show(Metric metric, double value, bool fahrenheit)
{
    const Unit unit = info(metric).unit;
    const bool known = !std::isnan(value);
    switch (unit)
    {
    case Unit::Celsius:
        return {known ? format(L"%.0f", fahrenheit ? value * 1.8 + 32 : value) : L"–", fahrenheit ? L"°F" : L"°C"};
    case Unit::Percent: return {known ? format(L"%.0f", value) : L"–", L"%"};
    case Unit::Megahertz: return {known ? format(L"%.0f", value) : L"–", L"MHz"};
    case Unit::Rpm: return {known ? format(L"%.0f", value) : L"–", L"rpm"};
    default: break;
    }
    if (!known) return {L"–", L"KB/s"};
    if (value < 1e6) return {format(L"%.0f", value / 1e3), L"KB/s"};
    return {decimal(value < 1e8 ? L"%.1f" : L"%.0f", value / 1e6), L"MB/s"};
}

std::wstring showText(Metric metric, double value, bool fahrenheit)
{
    const Shown shown = show(metric, value, fahrenheit);
    return shown.number + (shown.unit == L"%" ? L"" : L"\u00A0") + shown.unit;
}

std::wstring showBytes(double bytes)
{
    const double giga = bytes / (1 << 30);
    if (giga < 1000) return decimal(giga < 100 ? L"%.1f GB" : L"%.0f GB", giga);
    return decimal(L"%.2f TB", giga / 1024);
}
