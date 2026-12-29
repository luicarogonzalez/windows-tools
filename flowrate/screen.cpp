#include "screen.h"
#include "common.h"
#include "kraken.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
double level(Metric metric, double value)
{
    const MetricInfo& range = info(metric);
    return std::isnan(value) ? 0 : std::clamp((value - range.low) / (range.high - range.low), 0.0, 1.0);
}

struct Font
{
    HFONT handle;
    Font(float pixels, int weight) : handle(makeFont(static_cast<int>(pixels), weight, true)) {}
    ~Font() { DeleteObject(handle); }
};

RECT rows(float top, float bottom, float size) { return {0, long(top * size), long(size), long(bottom * size)}; }
} // namespace

MetricSet screenMetrics(const Screen& screen)
{
    if (screen.mode == ScreenMode::Single) return bit(screen.first);
    if (screen.mode == ScreenMode::Dual) return bit(screen.first) | bit(screen.second);
    return 0;
}

std::wstring screenKey(const Screen& screen, const Readings& readings, bool fahrenheit)
{
    std::wstring key = format(L"%d|%06lX%06lX%06lX%06lX|", static_cast<int>(screen.mode), screen.low, screen.high, screen.text, screen.background);
    if (screen.mode == ScreenMode::Image) return key + screen.image;
    if (screen.mode == ScreenMode::Liquid) return key;
    key += format(L"%d ", static_cast<int>(screen.first)) + showText(screen.first, readings[screen.first], fahrenheit);
    if (screen.mode == ScreenMode::Dual)
        key += format(L"|%d ", static_cast<int>(screen.second)) + showText(screen.second, readings[screen.second], fahrenheit);
    return key;
}

void drawScreen(Canvas& canvas, const Screen& screen, const Readings& readings, bool fahrenheit)
{
    const float size = static_cast<float>(canvas.width());
    canvas.fill(screen.background);
    const COLORREF faint = mix(screen.background, screen.text, 0.72);

    if (screen.mode == ScreenMode::Dual)
    {
        const Font number(size * .25f, FW_SEMIBOLD), label(size * .07f, FW_NORMAL);
        int row = 0;
        for (const Metric metric : {screen.first, screen.second})
        {
            const float top = row++ ? .53f : .12f;
            const Shown shown = show(metric, readings[metric], fahrenheit);
            canvas.text(std::wstring(info(metric).shortName) + L" · " + shown.unit, rows(top, top + .08f, size), label.handle, faint, DT_CENTER | DT_VCENTER);
            canvas.text(shown.number, rows(top + .07f, top + .31f, size), number.handle, screen.text, DT_CENTER | DT_VCENTER);
            const float amount = static_cast<float>(level(metric, readings[metric]));
            const RECT track{long(size * .25f), long(size * (top + .32f)), long(size * .75f), long(size * (top + .35f))};
            canvas.box(track, size, screen.text, .15f);
            canvas.box({track.left, track.top, track.left + long((track.right - track.left) * std::max(.06f, amount)), track.bottom}, size,
                       mix(screen.low, screen.high, amount));
        }
        return;
    }

    // One metric: the circle fills up like a pond, with two waves, and the color goes from cold to warm.
    const Metric metric = screen.mode == ScreenMode::Liquid ? Metric::LiquidTemp : screen.first;
    const double amount = level(metric, readings[metric]);
    const COLORREF water = mix(screen.low, screen.high, amount);
    const float surface = size * static_cast<float>(.88 - .72 * amount);
    for (int wave = 0; wave < 2; wave++)
    {
        std::vector<Point> crest;
        for (float x = 0; x <= size; x += size / 40)
            crest.push_back({x, surface - (wave ? 0 : size * .03f) +
                                    size * .022f * std::sin(float(x / size * 2.6 * std::numbers::pi + wave * 2.1))});
        canvas.wash(crest, size, water, wave ? .62f : .3f);
    }
    const Shown shown = show(metric, readings[metric], fahrenheit);
    const Font number(size * (shown.number.size() > 3 ? .28f : .38f), FW_SEMIBOLD), unit(size * .1f, FW_NORMAL), label(size * .075f, FW_NORMAL);
    canvas.text(info(metric).shortName, rows(.16f, .26f, size), label.handle, faint, DT_CENTER | DT_VCENTER);
    canvas.text(shown.number, rows(.27f, .69f, size), number.handle, screen.text, DT_CENTER | DT_VCENTER);
    canvas.text(shown.unit, rows(.68f, .81f, size), unit.handle, screen.text, DT_CENTER | DT_VCENTER);
}

std::vector<BYTE> photoFrom(const Canvas& canvas, int orientation)
{
    std::vector<BYTE> photo(PhotoBytes);
    const uint32_t* source = canvas.pixels();
    constexpr int Last = ScreenSize - 1;
    for (int y = 0; y < ScreenSize; y++)
        for (int x = 0; x < ScreenSize; x++)
        {
            int fromX = x, fromY = y;
            if (orientation == 1) fromX = y, fromY = Last - x; // a quarter turn to the right
            if (orientation == 2) fromX = Last - x, fromY = Last - y;
            if (orientation == 3) fromX = Last - y, fromY = x;
            const uint32_t pixel = source[fromY * ScreenSize + fromX];
            BYTE* target = &photo[(size_t(y) * ScreenSize + x) * 4];
            target[0] = static_cast<BYTE>(pixel >> 16);
            target[1] = static_cast<BYTE>(pixel >> 8);
            target[2] = static_cast<BYTE>(pixel);
        }
    return photo;
}

std::wstring readyImagePath(const std::wstring& image, int orientation) { return imagesFolder() + L"\\" + image + format(L".%d.ready", orientation * 90); }

std::wstring thumbnailPath(const std::wstring& image) { return imagesFolder() + L"\\" + image + L".preview"; }
