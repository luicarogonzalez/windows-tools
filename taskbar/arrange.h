// Win+arrows: snap the window to a half or a quarter of the screen, maximize it or move it to another monitor.
#pragma once
#include "common.h"

enum class Direction { Left, Right, Up, Down };

/// The place a window takes up on its monitor. Free is anything else.
enum class Place { Free, Maximized, Minimized, Left, Right, TopLeft, TopRight, BottomLeft, BottomRight };

struct Move
{
    Place place;
    int monitor; // how many monitors to the right; negative, to the left
    bool operator==(const Move&) const = default;
};

/// Where a window in that place goes.
Move nextPlace(Place current, Direction direction);
/// The area of a place within the monitor's work area.
RECT placeArea(Place place, const RECT& work);
/// The reverse: which place that area takes up.
Place placeOf(const RECT& area, const RECT& work);

void arrangeWindow(HWND window, Direction direction);
/// Moves it to another monitor, keeping its place or its size.
void moveToMonitor(HWND window, int step);
