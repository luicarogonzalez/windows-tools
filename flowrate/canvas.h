// Drawing with soft edges on an in-memory bitmap. Replaces GDI+ and Direct2D, which take up several MB.
#pragma once
#include "common.h"

#include <cstdint>
#include <string>
#include <vector>

struct Point
{
    float x, y;
};

COLORREF mix(COLORREF from, COLORREF to, double amount);

class Canvas
{
public:
    Canvas() = default;
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    ~Canvas() { release(); }

    bool resize(int width, int height);
    void release();
    HDC dc() const { return dc_; }
    int width() const { return width_; }
    int height() const { return height_; }
    /// Rows from top to bottom, 0xRRGGBB per point.
    uint32_t* pixels() const { GdiFlush(); return bits_; }

    void fill(COLORREF color);
    void box(const RECT& area, float radius, COLORREF color, float alpha = 1);
    void disc(Point center, float radius, COLORREF color, float alpha = 1);
    void line(Point from, Point to, float width, COLORREF color, float alpha = 1);
    void path(const std::vector<Point>& points, float width, COLORREF color);
    /// Faint fill between a line and its base.
    void wash(const std::vector<Point>& points, float base, COLORREF color, float alpha);
    void text(const std::wstring& text, RECT area, HFONT font, COLORREF color, UINT flags = DT_LEFT | DT_VCENTER);
    SIZE measure(const std::wstring& text, HFONT font) const;

private:
    void blend(int x, int y, COLORREF color, float alpha);

    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previous_ = nullptr;
    uint32_t* bits_ = nullptr;
    int width_ = 0, height_ = 0;
};

HFONT makeFont(int pixels, int weight, bool grayscale = false, const wchar_t* face = L"Segoe UI");
