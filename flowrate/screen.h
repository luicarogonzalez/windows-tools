// What can be seen on the pump's round screen.
#pragma once
#include "settings.h"
#include "canvas.h"

#include <vector>

MetricSet screenMetrics(const Screen& screen);
/// Sums up what would be shown: if it does not change, there is no need to send the photo again.
std::wstring screenKey(const Screen& screen, const Readings& readings, bool fahrenheit);
/// Draws on a square canvas of any size; the window also uses it as a preview.
void drawScreen(Canvas& canvas, const Screen& screen, const Readings& readings, bool fahrenheit);
/// Converts the 320 × 320 canvas to the pump's format, rotated in quarter turns.
std::vector<BYTE> photoFrom(const Canvas& canvas, int orientation);

/// The image already converted for the pump, and its thumbnail for the window.
std::wstring readyImagePath(const std::wstring& image, int orientation);
std::wstring thumbnailPath(const std::wstring& image);
constexpr int ThumbnailSize = 200;
