#include "shell.h"

#include <cmath>

namespace
{
// Measurements at 96 DPI.
constexpr int CellWidth = 38, CellHeight = 40, IconSize = 16;
}

SIZE HiddenIcons::measure()
{
    icons_ = shell.tray().shown(false);
    const int count = static_cast<int>(icons_.size());
    if (!count)
        return {};
    columns_ = static_cast<int>(std::ceil(std::sqrt(count)));
    return {columns_ * scale(CellWidth), (count + columns_ - 1) / columns_ * scale(CellHeight)};
}

void HiddenIcons::closed()
{
    pressed_ = -1;
    setHover(-1);
}

RECT HiddenIcons::cell(int position) const
{
    const int left = position % columns_ * scale(CellWidth), top = position / columns_ * scale(CellHeight);
    return {left, top, left + scale(CellWidth), top + scale(CellHeight)};
}

int HiddenIcons::positionAt(POINT point) const
{
    for (int i = 0; i < static_cast<int>(icons_.size()); i++)
        if (const RECT area = cell(i); PtInRect(&area, point))
            return i;
    return -1;
}

void HiddenIcons::setHover(int position)
{
    if (position == hover_)
        return;
    hover_ = position;
    redraw();
    RECT area{};
    if (position >= 0)
    {
        area = cell(position);
        MapWindowPoints(window(), nullptr, reinterpret_cast<POINT*>(&area), 2);
    }
    shell.hiddenIconHovered(position < 0 ? -1 : icons_[position], area, scale(96));
}

LRESULT HiddenIcons::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    POINT onScreen = point;
    ClientToScreen(window(), &onScreen);
    switch (message)
    {
    case WM_MOUSEMOVE:
    {
        if (pressed_ >= 0 && (std::abs(point.x - pressedAt_.x) > scale(8) || std::abs(point.y - pressedAt_.y) > scale(8)))
        {
            dragging_ = true;
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return 0;
        }
        trackLeave();
        const int position = positionAt(point);
        setHover(position);
        if (position >= 0)
            shell.tray().sendMouse(icons_[position], message, onScreen);
        return 0;
    }

    case WM_MOUSELEAVE:
        setHover(-1);
        return 0;

    case WM_LBUTTONDOWN:
        pressed_ = positionAt(point);
        pressedAt_ = point;
        SetCapture(window());
        break;

    case WM_LBUTTONUP:
    {
        const bool wasDragging = dragging_;
        const int icon = pressed_ >= 0 && pressed_ < static_cast<int>(icons_.size()) ? icons_[pressed_] : -1;
        ReleaseCapture();
        if (!wasDragging)
            break;
        if (icon >= 0 && shell.isOverBar(onScreen)) // dragged onto the bar: it stays there
            shell.tray().setPromoted(icon, true);
        return 0;
    }

    case WM_CAPTURECHANGED:
        pressed_ = -1;
        dragging_ = false;
        return 0;

    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
        break;

    default:
        return Panel::handle(message, wParam, lParam);
    }

    // Clicks go to the program that owns the icon.
    if (const int position = positionAt(point); position >= 0)
        shell.tray().sendMouse(icons_[position], message, onScreen);
    return 0;
}

void HiddenIcons::paint(Canvas& canvas)
{
    const std::vector<TrayIcon>& all = shell.tray().icons();
    for (int i = 0; i < static_cast<int>(icons_.size()); i++)
    {
        const RECT area = cell(i);
        if (i == hover_)
            canvas.fill(area, shell.theme().highlight, 26);
        const int size = scale(IconSize);
        if (icons_[i] < static_cast<int>(all.size()))
            canvas.image(all[icons_[i]].icon, (area.left + area.right - size) / 2, (area.top + area.bottom - size) / 2, size);
    }
}
