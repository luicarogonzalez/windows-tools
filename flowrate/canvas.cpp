#include "canvas.h"

#include <algorithm>
#include <cmath>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma optimize("gt", on) // speed matters here; the rest of the program is compiled for size

COLORREF mix(COLORREF from, COLORREF to, double amount)
{
    amount = std::clamp(amount, 0.0, 1.0);
    const auto channel = [&](int a, int b) { return static_cast<int>(std::lround(a + (b - a) * amount)); };
    return RGB(channel(GetRValue(from), GetRValue(to)), channel(GetGValue(from), GetGValue(to)), channel(GetBValue(from), GetBValue(to)));
}

HFONT makeFont(int pixels, int weight, bool grayscale, const wchar_t* face)
{
    return CreateFontW(-pixels, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       grayscale ? ANTIALIASED_QUALITY : CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

bool Canvas::resize(int width, int height)
{
    if (bits_ && width == width_ && height == height_) return true;
    release();
    BITMAPINFO info{};
    info.bmiHeader = {sizeof info.bmiHeader, width, -height, 1, 32, BI_RGB};
    dc_ = CreateCompatibleDC(nullptr);
    bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits_), nullptr, 0);
    if (!bitmap_)
    {
        release();
        return false;
    }
    previous_ = SelectObject(dc_, bitmap_);
    SetBkMode(dc_, TRANSPARENT);
    width_ = width;
    height_ = height;
    return true;
}

void Canvas::release()
{
    if (previous_) SelectObject(dc_, previous_);
    if (bitmap_) DeleteObject(bitmap_);
    if (dc_) DeleteDC(dc_);
    dc_ = nullptr;
    bitmap_ = nullptr;
    previous_ = nullptr;
    bits_ = nullptr;
    width_ = height_ = 0;
}

void Canvas::fill(COLORREF color)
{
    std::fill_n(pixels(), size_t(width_) * height_, RGB(GetBValue(color), GetGValue(color), GetRValue(color)));
}

void Canvas::blend(int x, int y, COLORREF color, float alpha)
{
    if (alpha <= 0) return;
    const uint32_t a = static_cast<uint32_t>(std::min(alpha, 1.f) * 256), b = 256 - a;
    uint32_t& pixel = bits_[size_t(y) * width_ + x];
    const uint32_t red = ((pixel >> 16 & 255) * b + GetRValue(color) * a) >> 8;
    const uint32_t green = ((pixel >> 8 & 255) * b + GetGValue(color) * a) >> 8;
    const uint32_t blue = ((pixel & 255) * b + GetBValue(color) * a) >> 8;
    pixel = red << 16 | green << 8 | blue;
}

// Each shape computes a point's distance to its edge; half a point on each side gives the soft edge.
void Canvas::box(const RECT& area, float radius, COLORREF color, float alpha)
{
    GdiFlush();
    const RECT bounds{0, 0, width_, height_};
    RECT visible;
    if (!IntersectRect(&visible, &area, &bounds)) return;
    radius = std::min({radius, (area.right - area.left) / 2.f, (area.bottom - area.top) / 2.f});
    const int corner = static_cast<int>(std::ceil(radius));
    const uint32_t solid = RGB(GetBValue(color), GetGValue(color), GetRValue(color));
    const auto span = [&](int y, int from, int to) {
        if (alpha >= 1) std::fill(bits_ + size_t(y) * width_ + from, bits_ + size_t(y) * width_ + std::max(from, to), solid);
        else for (int x = from; x < to; x++) blend(x, y, color, alpha);
    };
    for (int y = visible.top; y < visible.bottom; y++)
    {
        // Only the four corners need the computation; the rest is a uniform color.
        const float dy = std::max(area.top + radius - (y + .5f), y + .5f - (area.bottom - radius));
        if (dy <= 0)
        {
            span(y, visible.left, visible.right);
            continue;
        }
        const int left = std::clamp<int>(area.left + corner, visible.left, visible.right), right = std::clamp<int>(area.right - corner, left, visible.right);
        const auto edge = [&](int x, float dx) {
            blend(x, y, color, (dx > 0 ? std::clamp(radius - std::sqrt(dx * dx + dy * dy) + .5f, 0.f, 1.f) : 1.f) * alpha);
        };
        for (int x = visible.left; x < left; x++) edge(x, area.left + radius - (x + .5f));
        span(y, left, right);
        for (int x = right; x < visible.right; x++) edge(x, x + .5f - (area.right - radius));
    }
}

void Canvas::disc(Point center, float radius, COLORREF color, float alpha)
{
    GdiFlush();
    const int left = std::max(0, int(center.x - radius - 1)), right = std::min(width_, int(center.x + radius + 2));
    const int top = std::max(0, int(center.y - radius - 1)), bottom = std::min(height_, int(center.y + radius + 2));
    for (int y = top; y < bottom; y++)
        for (int x = left; x < right; x++)
            blend(x, y, color, std::clamp(radius - std::hypot(x + .5f - center.x, y + .5f - center.y) + .5f, 0.f, 1.f) * alpha);
}

void Canvas::line(Point from, Point to, float width, COLORREF color, float alpha)
{
    GdiFlush();
    const float half = width / 2, dx = to.x - from.x, dy = to.y - from.y, length = dx * dx + dy * dy;
    const int left = std::max(0, int(std::min(from.x, to.x) - half - 1)), right = std::min(width_, int(std::max(from.x, to.x) + half + 2));
    const int top = std::max(0, int(std::min(from.y, to.y) - half - 1)), bottom = std::min(height_, int(std::max(from.y, to.y) + half + 2));
    for (int y = top; y < bottom; y++)
        for (int x = left; x < right; x++)
        {
            const float px = x + .5f - from.x, py = y + .5f - from.y;
            const float along = length > 0 ? std::clamp((px * dx + py * dy) / length, 0.f, 1.f) : 0.f;
            blend(x, y, color, std::clamp(half - std::hypot(px - along * dx, py - along * dy) + .5f, 0.f, 1.f) * alpha);
        }
}

void Canvas::path(const std::vector<Point>& points, float width, COLORREF color)
{
    for (size_t i = 1; i < points.size(); i++) line(points[i - 1], points[i], width, color);
}

void Canvas::wash(const std::vector<Point>& points, float base, COLORREF color, float alpha)
{
    GdiFlush();
    for (size_t i = 1; i < points.size(); i++)
    {
        const Point a = points[i - 1], b = points[i];
        for (int x = std::max(0, int(std::ceil(a.x))); x < b.x && x < width_; x++)
        {
            const float top = a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x);
            for (int y = std::max(0, int(top)); y < base && y < height_; y++) blend(x, y, color, alpha * std::min(1.f, y + 1 - top));
        }
    }
}

void Canvas::text(const std::wstring& text, RECT area, HFONT font, COLORREF color, UINT flags)
{
    const HGDIOBJ previous = SelectObject(dc_, font);
    SetTextColor(dc_, color);
    if (!(flags & DT_WORDBREAK)) flags |= DT_SINGLELINE | DT_END_ELLIPSIS;
    DrawTextW(dc_, text.c_str(), static_cast<int>(text.size()), &area, flags | DT_NOPREFIX);
    SelectObject(dc_, previous);
}

SIZE Canvas::measure(const std::wstring& text, HFONT font) const
{
    const HGDIOBJ previous = SelectObject(dc_, font);
    SIZE size{};
    GetTextExtentPoint32W(dc_, text.c_str(), static_cast<int>(text.size()), &size);
    SelectObject(dc_, previous);
    return size;
}
