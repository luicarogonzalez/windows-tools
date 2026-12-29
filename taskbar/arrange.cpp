#include "arrange.h"

#include <dwmapi.h>

#include <algorithm>
#include <cstdlib>

#pragma comment(lib, "dwmapi.lib")

namespace
{
/// Where each window was before it was snapped, to put it back there.
struct Remembered { HWND window; RECT area; };
std::vector<Remembered> remembered;

RECT workArea(HMONITOR monitor)
{
    MONITORINFO info{sizeof info};
    GetMonitorInfoW(monitor, &info);
    return info.rcWork;
}

/// The monitor that many places away, counting from left to right. If there are no more, the same one.
HMONITOR neighbor(HMONITOR current, int step)
{
    std::vector<HMONITOR> monitors;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, RECT*, LPARAM list) -> BOOL {
        reinterpret_cast<std::vector<HMONITOR>*>(list)->push_back(monitor);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&monitors));
    std::sort(monitors.begin(), monitors.end(), [](HMONITOR a, HMONITOR b) { return workArea(a).left < workArea(b).left; });
    const auto found = std::find(monitors.begin(), monitors.end(), current);
    const ptrdiff_t index = found - monitors.begin() + step;
    return index >= 0 && index < static_cast<ptrdiff_t>(monitors.size()) ? monitors[index] : current;
}

/// The invisible borders Windows leaves around windows so the mouse can grab them.
RECT invisibleBorders(HWND window)
{
    RECT outer, seen;
    if (!GetWindowRect(window, &outer) || FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &seen, sizeof seen)))
        return {};
    return {seen.left - outer.left, seen.top - outer.top, outer.right - seen.right, outer.bottom - seen.bottom};
}

void moveWindow(HWND window, RECT area)
{
    if (IsZoomed(window) || IsIconic(window))
        ShowWindow(window, SW_RESTORE);
    const RECT borders = invisibleBorders(window);
    SetWindowPos(window, nullptr, area.left - borders.left, area.top - borders.top, area.right - area.left + borders.left + borders.right,
                 area.bottom - area.top + borders.top + borders.bottom, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

Place currentPlace(HWND window, const RECT& work)
{
    if (IsIconic(window))
        return Place::Minimized;
    if (IsZoomed(window))
        return Place::Maximized;
    RECT seen;
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &seen, sizeof seen)))
        GetWindowRect(window, &seen);
    return placeOf(seen, work);
}

bool canArrange(HWND window)
{
    return window && !IsHungAppWindow(window) && GetWindowLongPtrW(window, GWL_STYLE) & (WS_THICKFRAME | WS_MAXIMIZEBOX);
}
}

Move nextPlace(Place current, Direction direction)
{
    using enum Place;
    const bool left = direction == Direction::Left, right = direction == Direction::Right, up = direction == Direction::Up;
    switch (current)
    {
    case Maximized: return {left ? Left : right ? Right : up ? Maximized : Free, 0};
    case Minimized: return {up ? Free : Minimized, 0};
    case Left: return left ? Move{Right, -1} : right ? Move{Free, 0} : Move{up ? TopLeft : BottomLeft, 0};
    case Right: return right ? Move{Left, 1} : left ? Move{Free, 0} : Move{up ? TopRight : BottomRight, 0};
    case TopLeft: return left ? Move{TopRight, -1} : right ? Move{TopRight, 0} : Move{up ? Maximized : Left, 0};
    case TopRight: return right ? Move{TopLeft, 1} : left ? Move{TopLeft, 0} : Move{up ? Maximized : Right, 0};
    case BottomLeft: return left ? Move{BottomRight, -1} : right ? Move{BottomRight, 0} : Move{up ? Left : Minimized, 0};
    case BottomRight: return right ? Move{BottomLeft, 1} : left ? Move{BottomLeft, 0} : Move{up ? Right : Minimized, 0};
    default: return {left ? Left : right ? Right : up ? Maximized : Minimized, 0};
    }
}

RECT placeArea(Place place, const RECT& work)
{
    using enum Place;
    const LONG middleX = (work.left + work.right) / 2, middleY = (work.top + work.bottom) / 2;
    RECT area = work;
    if (place == Left || place == TopLeft || place == BottomLeft)
        area.right = middleX;
    if (place == Right || place == TopRight || place == BottomRight)
        area.left = middleX;
    if (place == TopLeft || place == TopRight)
        area.bottom = middleY;
    if (place == BottomLeft || place == BottomRight)
        area.top = middleY;
    return area;
}

Place placeOf(const RECT& area, const RECT& work)
{
    constexpr int Tolerance = 2; // some programs round their size
    using enum Place;
    for (Place place : {Left, Right, TopLeft, TopRight, BottomLeft, BottomRight})
    {
        const RECT expected = placeArea(place, work);
        if (std::abs(area.left - expected.left) <= Tolerance && std::abs(area.top - expected.top) <= Tolerance &&
            std::abs(area.right - expected.right) <= Tolerance && std::abs(area.bottom - expected.bottom) <= Tolerance)
            return place;
    }
    return Free;
}

void arrangeWindow(HWND window, Direction direction)
{
    if (!canArrange(window))
        return;
    std::erase_if(remembered, [](const Remembered& entry) { return !IsWindow(entry.window); });
    const auto saved = std::find_if(remembered.begin(), remembered.end(), [&](const Remembered& entry) { return entry.window == window; });

    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    const Place current = currentPlace(window, workArea(monitor));
    const Move move = nextPlace(current, direction);
    const HMONITOR target = neighbor(monitor, move.monitor);
    if (move.monitor && target == monitor)
        return; // no more monitors on that side

    if (move.place == Place::Minimized)
        ShowWindowAsync(window, SW_MINIMIZE);
    else if (move.place == Place::Maximized)
        ShowWindowAsync(window, SW_MAXIMIZE);
    else if (move.place == Place::Free)
    {
        if (current == Place::Maximized || current == Place::Minimized || saved == remembered.end())
            ShowWindowAsync(window, SW_RESTORE);
        else
            moveWindow(window, saved->area);
        if (saved != remembered.end())
            remembered.erase(saved);
    }
    else
    {
        if (current == Place::Free && saved == remembered.end())
        {
            Remembered entry{window, {}};
            if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &entry.area, sizeof entry.area)))
                GetWindowRect(window, &entry.area);
            remembered.push_back(entry);
        }
        moveWindow(window, placeArea(move.place, workArea(target)));
    }
}

void moveToMonitor(HWND window, int step)
{
    const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), target = neighbor(monitor, step);
    if (!canArrange(window) || target == monitor || IsIconic(window))
        return;
    const RECT from = workArea(monitor), to = workArea(target);
    const Place place = currentPlace(window, from);
    if (place != Place::Free && place != Place::Maximized)
        return moveWindow(window, placeArea(place, to));

    RECT seen;
    const bool maximized = place == Place::Maximized;
    if (maximized)
        ShowWindow(window, SW_RESTORE);
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &seen, sizeof seen)))
        GetWindowRect(window, &seen);
    const int width = std::min<int>(seen.right - seen.left, to.right - to.left), height = std::min<int>(seen.bottom - seen.top, to.bottom - to.top);
    const int left = std::clamp<int>(to.left + seen.left - from.left, to.left, to.right - width);
    const int top = std::clamp<int>(to.top + seen.top - from.top, to.top, to.bottom - height);
    moveWindow(window, {left, top, left + width, top + height});
    if (maximized)
        ShowWindowAsync(window, SW_MAXIMIZE);
}
