// Icons as pixels, and the canvas the bar is drawn on.
#pragma once
#include "common.h"

/// Square, in BGRA with the color already multiplied by the opacity. Takes up much less than an HICON.
struct Image
{
    int size = 0;
    std::vector<uint32_t> pixels;
    bool empty() const { return pixels.empty(); }
};

Image resize(const Image& source, int size);
/// Whether two images of the same size show practically the same thing.
bool looksLike(const Image& a, const Image& b);

/// With size 0, whatever size the icon has.
Image imageFromIcon(HICON icon, int size = 0);
Image imageFromFile(const std::wstring& path, int index, int size);
/// A Store app's icon.
Image imageFromStoreApp(const std::wstring& id, int size);
/// A symbol from the Windows icon font.
Image imageFromGlyph(wchar_t glyph, int size, COLORREF color);
/// The Windows logo on the Start button.
Image startLogo(int size, COLORREF color);

constexpr wchar_t TextFace[] = L"Segoe UI", GlyphFace[] = L"Segoe MDL2 Assets";
/// A font of the requested height, in pixels. It is created once and reused: it must not be deleted.
HFONT font(int height, const wchar_t* face = TextFace, int weight = FW_NORMAL);
/// The width and height a text takes up; if maxWidth is not 0, broken into as many lines as needed.
SIZE textSize(const std::wstring& text, HFONT font, int maxWidth = 0);

uint32_t mix(uint32_t under, COLORREF over, int alpha);

/// Draws in memory and, when destroyed, copies the result to the window in one go, without flicker.
class Canvas
{
public:
    Canvas(HDC target, const RECT& area);
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    /// Each column of the window in its color.
    void backdrop(const std::vector<uint32_t>& columns);
    void fill(const RECT& area, COLORREF color, int alpha = 255);
    void image(const Image& image, int x, int y, int size);
    void text(const std::wstring& text, const RECT& area, HFONT font, COLORREF color, UINT format = DT_CENTER, int alpha = 255);
    /// Several lines, from the top left. What does not fit ends in an ellipsis.
    void paragraph(const std::wstring& text, const RECT& area, HFONT font, COLORREF color, int alpha = 255);

private:
    void drawText(const std::wstring& text, const RECT& area, HFONT font, COLORREF color, UINT format, int alpha);
    RECT clip(const RECT& area) const;
    uint32_t* row(int y) const { return pixels_ + static_cast<size_t>(y - area_.top) * (area_.right - area_.left) - area_.left; }

    HDC target_, dc_ = nullptr;
    RECT area_;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ original_ = nullptr;
    uint32_t* pixels_ = nullptr;
};
