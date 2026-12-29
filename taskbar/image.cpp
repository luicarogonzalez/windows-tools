#include "image.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdlib>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

namespace
{
BITMAPINFO bitmapInfo(int width, int height)
{
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    return info;
}

int channel(uint32_t pixel, int shift) { return pixel >> shift & 0xFF; }

int naturalSize(HICON icon)
{
    ICONINFO info;
    if (!GetIconInfo(icon, &info))
        return 0;
    BITMAP mask{};
    GetObjectW(info.hbmMask, sizeof mask, &mask);
    DeleteObject(info.hbmMask);
    if (info.hbmColor)
        DeleteObject(info.hbmColor);
    return mask.bmWidth;
}
}

uint32_t mix(uint32_t under, COLORREF over, int alpha)
{
    auto blend = [&](int from, int to) { return static_cast<uint32_t>(from + (to - from) * alpha / 255); };
    return blend(channel(under, 16), GetRValue(over)) << 16 | blend(channel(under, 8), GetGValue(over)) << 8 |
           blend(channel(under, 0), GetBValue(over));
}

Image resize(const Image& source, int size)
{
    if (source.size == size || source.empty())
        return source;

    // Each new pixel is the average of the ones it covers in the original, counting partial ones.
    Image result{size, std::vector<uint32_t>(static_cast<size_t>(size) * size)};
    const double ratio = static_cast<double>(source.size) / size;
    for (int y = 0; y < size; y++)
    {
        for (int x = 0; x < size; x++)
        {
            const double left = x * ratio, top = y * ratio, right = left + ratio, bottom = top + ratio;
            double sum[4]{}, total = 0;
            for (int sy = static_cast<int>(top); sy < std::min<double>(bottom, source.size); sy++)
            {
                const double height = std::min<double>(bottom, sy + 1) - std::max<double>(top, sy);
                for (int sx = static_cast<int>(left); sx < std::min<double>(right, source.size); sx++)
                {
                    const double weight = height * (std::min<double>(right, sx + 1) - std::max<double>(left, sx));
                    const uint32_t pixel = source.pixels[static_cast<size_t>(sy) * source.size + sx];
                    for (int i = 0; i < 4; i++)
                        sum[i] += weight * channel(pixel, i * 8);
                    total += weight;
                }
            }
            uint32_t pixel = 0;
            for (int i = 0; i < 4 && total > 0; i++)
                pixel |= static_cast<uint32_t>(sum[i] / total + 0.5) << i * 8;
            result.pixels[static_cast<size_t>(y) * size + x] = pixel;
        }
    }
    return result;
}

bool looksLike(const Image& a, const Image& b)
{
    if (a.empty() || a.size != b.size)
        return false;
    constexpr int Tolerance = 12; // out of 255, on average per channel
    long long difference = 0;
    for (size_t i = 0; i < a.pixels.size(); i++)
        for (int shift = 0; shift < 32; shift += 8)
            difference += std::abs(channel(a.pixels[i], shift) - channel(b.pixels[i], shift));
    return difference < static_cast<long long>(a.pixels.size()) * 4 * Tolerance;
}

Image imageFromIcon(HICON icon, int size)
{
    const int natural = icon ? naturalSize(icon) : 0;
    if (natural <= 0 || natural > 256)
        return {};

    // It is drawn on black and on white: the difference gives the transparency, even for old icons.
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info = bitmapInfo(natural, natural * 2);
    uint32_t* drawn = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&drawn), nullptr, 0);
    Image result;
    if (bitmap)
    {
        HGDIOBJ original = SelectObject(dc, bitmap);
        const size_t count = static_cast<size_t>(natural) * natural;
        std::fill(drawn + count, drawn + count * 2, 0xFFFFFF);
        DrawIconEx(dc, 0, 0, icon, natural, natural, 0, nullptr, DI_NORMAL);
        DrawIconEx(dc, 0, natural, icon, natural, natural, 0, nullptr, DI_NORMAL);
        GdiFlush();

        result = {natural, std::vector<uint32_t>(count)};
        for (size_t i = 0; i < count; i++)
        {
            const uint32_t onBlack = drawn[i], onWhite = drawn[count + i];
            const int alpha = std::clamp(255 - (channel(onWhite, 8) - channel(onBlack, 8)), 0, 255);
            result.pixels[i] = static_cast<uint32_t>(alpha) << 24;
            for (int shift = 0; shift < 24; shift += 8)
                result.pixels[i] |= static_cast<uint32_t>(std::min(channel(onBlack, shift), alpha)) << shift;
        }
        SelectObject(dc, original);
        DeleteObject(bitmap);
    }
    DeleteDC(dc);
    return size ? resize(result, size) : result;
}

Image imageFromFile(const std::wstring& path, int index, int size)
{
    HICON icon = nullptr;
    UINT id;
    if (path.empty() || PrivateExtractIconsW(path.c_str(), index, size, size, &icon, &id, 1, 0) == UINT_MAX || !icon)
        return {};
    Image result = imageFromIcon(icon);
    DestroyIcon(icon);
    return result;
}

Image imageFromStoreApp(const std::wstring& id, int size)
{
    ComPtr<IShellItemImageFactory> factory;
    HBITMAP bitmap = nullptr;
    if (FAILED(SHCreateItemFromParsingName((AppsFolder + id).c_str(), nullptr, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->GetImage({size, size}, SIIGBF_ICONONLY, &bitmap)))
        return {};
    Image result{size, std::vector<uint32_t>(static_cast<size_t>(size) * size)};
    BITMAPINFO info = bitmapInfo(size, size);
    HDC dc = GetDC(nullptr);
    const int lines = GetDIBits(dc, bitmap, 0, size, result.pixels.data(), &info, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    DeleteObject(bitmap);
    return lines == size ? result : Image{};
}

HFONT font(int height, const wchar_t* face, int weight)
{
    struct Entry { int height, weight; const wchar_t* face; HFONT font; };
    static std::vector<Entry> created;
    for (const Entry& entry : created)
        if (entry.height == height && entry.weight == weight && entry.face == face)
            return entry.font;
    // Symbols, with simple smoothing; text, with the kind that Canvas turns into grays.
    const DWORD quality = face == GlyphFace ? ANTIALIASED_QUALITY : CLEARTYPE_QUALITY;
    return created.emplace_back(height, weight, face,
                                CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                            CLIP_DEFAULT_PRECIS, quality, DEFAULT_PITCH, face)).font;
}

SIZE textSize(const std::wstring& text, HFONT font, int maxWidth)
{
    HDC dc = GetDC(nullptr);
    HGDIOBJ previous = SelectObject(dc, font);
    RECT area{0, 0, maxWidth, 0};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, DT_CALCRECT | DT_NOPREFIX | (maxWidth ? DT_WORDBREAK | DT_EDITCONTROL : 0));
    SelectObject(dc, previous);
    ReleaseDC(nullptr, dc);
    return {area.right, area.bottom};
}

Image imageFromGlyph(wchar_t glyph, int size, COLORREF color)
{
    // It is drawn in white on black: how light each point is gives its opacity.
    BITMAPINFO info = bitmapInfo(size, size);
    uint32_t* drawn = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&drawn), nullptr, 0);
    Image result{size, std::vector<uint32_t>(static_cast<size_t>(size) * size)};
    if (bitmap)
    {
        HGDIOBJ originalBitmap = SelectObject(dc, bitmap), originalFont = SelectObject(dc, font(size, GlyphFace));
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkColor(dc, RGB(0, 0, 0));
        RECT box{0, 0, size, size};
        DrawTextW(dc, &glyph, 1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        GdiFlush();
        for (size_t i = 0; i < result.pixels.size(); i++)
        {
            const int alpha = channel(drawn[i], 8);
            result.pixels[i] = static_cast<uint32_t>(alpha) << 24 | mix(0, color, alpha);
        }
        SelectObject(dc, originalBitmap);
        SelectObject(dc, originalFont);
        DeleteObject(bitmap);
    }
    DeleteDC(dc);
    return result;
}

Image startLogo(int size, COLORREF color)
{
    // Four panes in perspective. For each one: left and right sides, and the height of each corner, out of 87.6.
    struct Pane { double left, right, topLeft, topRight, bottomLeft, bottomRight; };
    constexpr Pane Panes[] = {{0, 35.7, 12.4, 7.54, 42.17, 41.96}, {40, 87.3, 6.9, 0, 41.9, 41.53},
                              {0, 35.7, 45.7, 45.93, 75.48, 80.38}, {40, 87.3, 46.18, 46.25, 80.92, 87.6}};
    constexpr double Extent = 87.6;
    constexpr int Fine = 8; // each pixel is sampled at 8 × 8 points to smooth the edges

    Image result{size, std::vector<uint32_t>(static_cast<size_t>(size) * size)};
    for (int y = 0; y < size * Fine; y++)
        for (int x = 0; x < size * Fine; x++)
        {
            const double px = (x + 0.5) * Extent / (size * Fine), py = (y + 0.5) * Extent / (size * Fine);
            for (const Pane& pane : Panes)
            {
                const double along = (px - pane.left) / (pane.right - pane.left);
                if (along >= 0 && along <= 1 && py >= pane.topLeft + (pane.topRight - pane.topLeft) * along &&
                    py <= pane.bottomLeft + (pane.bottomRight - pane.bottomLeft) * along)
                    result.pixels[static_cast<size_t>(y / Fine) * size + x / Fine]++;
            }
        }
    for (uint32_t& pixel : result.pixels)
    {
        const uint32_t alpha = pixel * 255 / (Fine * Fine);
        pixel = alpha << 24 | mix(0, color, static_cast<int>(alpha));
    }
    return result;
}

Canvas::Canvas(HDC target, const RECT& area) : target_(target), area_(area)
{
    dc_ = CreateCompatibleDC(target);
    BITMAPINFO info = bitmapInfo(area.right - area.left, area.bottom - area.top);
    bitmap_ = CreateDIBSection(target, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels_), nullptr, 0);
    original_ = SelectObject(dc_, bitmap_);
    SetViewportOrgEx(dc_, -area.left, -area.top, nullptr);
}

Canvas::~Canvas()
{
    BitBlt(target_, area_.left, area_.top, area_.right - area_.left, area_.bottom - area_.top, dc_, area_.left, area_.top, SRCCOPY);
    SelectObject(dc_, original_);
    DeleteObject(bitmap_);
    DeleteDC(dc_);
}

RECT Canvas::clip(const RECT& area) const
{
    RECT result;
    return pixels_ && IntersectRect(&result, &area, &area_) ? result : RECT{};
}

void Canvas::backdrop(const std::vector<uint32_t>& columns)
{
    const RECT area = clip({0, area_.top, static_cast<LONG>(columns.size()), area_.bottom});
    for (int y = area.top; y < area.bottom; y++)
        std::copy(columns.begin() + area.left, columns.begin() + area.right, row(y) + area.left);
}

void Canvas::fill(const RECT& target, COLORREF color, int alpha)
{
    const RECT area = clip(target);
    for (int y = area.top; y < area.bottom; y++)
        for (int x = area.left; x < area.right; x++)
            row(y)[x] = mix(row(y)[x], color, alpha);
}

void Canvas::image(const Image& source, int x, int y, int size)
{
    if (source.empty())
        return;
    if (source.size != size)
        return image(resize(source, size), x, y, size);

    const RECT area = clip({x, y, x + size, y + size});
    for (int py = area.top; py < area.bottom; py++)
    {
        for (int px = area.left; px < area.right; px++)
        {
            const uint32_t over = source.pixels[static_cast<size_t>(py - y) * size + px - x];
            const int through = 255 - channel(over, 24);
            uint32_t& under = row(py)[px];
            uint32_t mixed = 0;
            for (int shift = 0; shift < 24; shift += 8)
                mixed |= static_cast<uint32_t>(std::min(255, channel(over, shift) + channel(under, shift) * through / 255)) << shift;
            under = mixed;
        }
    }
}

void Canvas::text(const std::wstring& text, const RECT& area, HFONT font, COLORREF color, UINT format, int alpha)
{
    drawText(text, area, font, color, format | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, alpha);
}

void Canvas::paragraph(const std::wstring& text, const RECT& area, HFONT font, COLORREF color, int alpha)
{
    drawText(text, area, font, color, DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS | DT_NOPREFIX, alpha);
}

void Canvas::drawText(const std::wstring& text, const RECT& target, HFONT font, COLORREF color, UINT format, int alpha)
{
    const RECT area = clip(target);
    if (IsRectEmpty(&area))
        return;

    // It is drawn separately in white on black and used as a mask. Averaging ClearType's three colors gives the same
    // gray smoothing Windows uses on transparent surfaces; the one GDI offers makes the letters thicker.
    const int width = target.right - target.left, height = target.bottom - target.top;
    BITMAPINFO info = bitmapInfo(width, height);
    uint32_t* mask = nullptr;
    HDC dc = CreateCompatibleDC(dc_);
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&mask), nullptr, 0);
    if (bitmap)
    {
        HGDIOBJ originalBitmap = SelectObject(dc, bitmap), originalFont = SelectObject(dc, font);
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkColor(dc, RGB(0, 0, 0));
        RECT box{0, 0, width, height};
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &box, format);
        GdiFlush();
        for (int y = area.top; y < area.bottom; y++)
            for (int x = area.left; x < area.right; x++)
            {
                const uint32_t covered = mask[static_cast<size_t>(y - target.top) * width + x - target.left];
                if (covered & 0xFFFFFF)
                    row(y)[x] = mix(row(y)[x], color, (channel(covered, 0) + channel(covered, 8) + channel(covered, 16)) / 3 * alpha / 255);
            }
        SelectObject(dc, originalBitmap);
        SelectObject(dc, originalFont);
        DeleteObject(bitmap);
    }
    DeleteDC(dc);
}
