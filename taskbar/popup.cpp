#include "shell.h"

#include <algorithm>

#pragma comment(lib, "dwmapi.lib")

namespace
{
// The same name as the thumbnails of the Windows taskbar. Chromium (Chrome, Slack, Discord…) stops drawing its covered windows, and
// looks for a window with this name to start again: that way they are ready by the time one is chosen, not after.
constexpr wchar_t PopupClass[] = L"TaskListThumbnailWnd";
constexpr wchar_t CloseGlyph[] = L"\uE8BB";

// Measurements at 96 DPI.
constexpr int Padding = 8, SmallIcon = 16, TitleHeight = 32, PreviewWidth = 200, PreviewHeight = 114, CloseSize = 32;
constexpr int ListWidth = 320, ListRow = 32;

int width(const RECT& area) { return area.right - area.left; }
int height(const RECT& area) { return area.bottom - area.top; }
}

bool Popup::create(HINSTANCE instance)
{
    WNDCLASSEXW type{sizeof type};
    type.lpfnWndProc = windowProc;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = PopupClass;
    RegisterClassExW(&type);
    return CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, PopupClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                           instance, this) != nullptr;
}

void Popup::setDpi(int dpi)
{
    if (dpi == dpi_)
        return;
    dpi_ = dpi;
    textFont_ = font(scale(12));
    iconFont_ = font(scale(10), GlyphFace);
}

void Popup::place(int width, int height, int gap)
{
    MONITORINFO monitor{sizeof monitor};
    GetMonitorInfoW(MonitorFromRect(&anchor_, MONITOR_DEFAULTTONEAREST), &monitor);
    const int center = (anchor_.left + anchor_.right) / 2;
    const int left = std::clamp<int>(center - width / 2, monitor.rcMonitor.left, std::max<int>(monitor.rcMonitor.left, monitor.rcMonitor.right - width));
    SetWindowPos(window_, HWND_TOPMOST, left, anchor_.top - height - gap, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(window_, nullptr, FALSE);
    visible_ = true;
}

void Popup::showLabel(const RECT& anchor, int dpi, const std::wstring& text)
{
    clear();
    setDpi(dpi);
    anchor_ = anchor;
    label_ = text;
    std::erase(label_, L'\r');
    const SIZE size = textSize(label_, textFont_);
    place(size.cx + scale(12), size.cy + scale(6), scale(4));
}

void Popup::showWindows(const RECT& anchor, int dpi, COLORREF background, const Image& icon, const std::vector<HWND>& windows)
{
    clear();
    setDpi(dpi);
    anchor_ = anchor;
    background_ = background;
    icon_ = resize(icon, scale(SmallIcon));
    layOut(windows);
}

void Popup::layOut(const std::vector<HWND>& windows)
{
    MONITORINFO monitor{sizeof monitor};
    GetMonitorInfoW(MonitorFromRect(&anchor_, MONITOR_DEFAULTTONEAREST), &monitor);
    const int count = static_cast<int>(windows.size());
    const int itemWidth = scale(PreviewWidth + 2 * Padding), itemHeight = scale(TitleHeight + PreviewHeight + Padding);
    asList_ = count * itemWidth > width(monitor.rcMonitor);

    for (int i = 0; i < count; i++)
    {
        Item item{windows[i], {}, {}, {}, nullptr};
        if (asList_)
            item.area = {0, i * scale(ListRow), scale(ListWidth), (i + 1) * scale(ListRow)};
        else
        {
            item.area = {i * itemWidth, 0, (i + 1) * itemWidth, itemHeight};
            item.preview = {item.area.left + scale(Padding), scale(TitleHeight), item.area.right - scale(Padding), itemHeight - scale(Padding)};
        }
        item.close = {item.area.right - scale(CloseSize), item.area.top, item.area.right, item.area.top + scale(CloseSize)};
        items_.push_back(item);
    }
    if (asList_)
        place(scale(ListWidth), count * scale(ListRow), 0);
    else
        place(count * itemWidth, itemHeight, 0);
    if (!asList_)
        for (Item& item : items_)
            connectThumbnail(item);
}

void Popup::connectThumbnail(Item& item)
{
    // Windows composes the picture directly on the graphics card: nothing is copied here.
    SIZE source{};
    if (FAILED(DwmRegisterThumbnail(window_, item.window, &item.thumbnail)) || FAILED(DwmQueryThumbnailSourceSize(item.thumbnail, &source)) ||
        source.cx <= 0 || source.cy <= 0)
        return;
    const RECT& box = item.preview;
    const double ratio = std::min({1.0, static_cast<double>(width(box)) / source.cx, static_cast<double>(height(box)) / source.cy});
    const int shownWidth = std::max(1, static_cast<int>(source.cx * ratio)), shownHeight = std::max(1, static_cast<int>(source.cy * ratio));
    DWM_THUMBNAIL_PROPERTIES properties{};
    properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE;
    properties.fVisible = TRUE;
    properties.rcDestination.left = box.left + (width(box) - shownWidth) / 2;
    properties.rcDestination.top = box.top + (height(box) - shownHeight) / 2;
    properties.rcDestination.right = properties.rcDestination.left + shownWidth;
    properties.rcDestination.bottom = properties.rcDestination.top + shownHeight;
    DwmUpdateThumbnailProperties(item.thumbnail, &properties);
}

void Popup::clear()
{
    for (const Item& item : items_)
        if (item.thumbnail)
            DwmUnregisterThumbnail(item.thumbnail);
    items_.clear();
    label_.clear();
    hover_ = -1;
    onClose_ = false;
}

void Popup::hide()
{
    if (!visible_)
        return;
    visible_ = false;
    if (pressed_)
        ReleaseCapture();
    ShowWindow(window_, SW_HIDE);
    clear();
    icon_ = {};
}

bool Popup::holds(POINT cursor) const
{
    RECT area;
    GetWindowRect(window_, &area);
    return pressed_ || PtInRect(&anchor_, cursor) || (!items_.empty() && PtInRect(&area, cursor));
}

void Popup::forget(HWND window)
{
    std::vector<HWND> rest;
    for (const Item& item : items_)
        if (item.window != window)
            rest.push_back(item.window);
    if (rest.size() == items_.size())
        return;
    clear();
    if (rest.empty())
        hide();
    else
        layOut(rest);
}

void Popup::titleChanged(HWND window)
{
    for (const Item& item : items_)
        if (item.window == window)
        {
            const RECT title{item.area.left, item.area.top, item.area.right, item.area.top + scale(TitleHeight)};
            InvalidateRect(window_, &title, FALSE);
        }
}

int Popup::itemAt(POINT point) const
{
    for (int i = 0; i < static_cast<int>(items_.size()); i++)
        if (PtInRect(&items_[i].area, point))
            return i;
    return -1;
}

void Popup::setHover(int item, bool onClose)
{
    if (item == hover_ && onClose == onClose_)
        return;
    hover_ = item;
    onClose_ = onClose;
    InvalidateRect(window_, nullptr, FALSE);
}

LRESULT CALLBACK Popup::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE)
    {
        Popup* created = static_cast<Popup*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        created->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
    }
    Popup* popup = reinterpret_cast<Popup*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return popup ? popup->handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Popup::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message)
    {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT info;
        HDC dc = BeginPaint(window_, &info);
        if (!IsRectEmpty(&info.rcPaint))
            paint(dc, info.rcPaint);
        EndPaint(window_, &info);
        return 0;
    }

    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, window_, 0};
        TrackMouseEvent(&track);
        const int item = itemAt(point);
        setHover(item, item >= 0 && PtInRect(&items_[item].close, point));
        return 0;
    }

    case WM_MOUSELEAVE:
        setHover(-1, false);
        return 0;

    case WM_LBUTTONDOWN:
        if (const int item = itemAt(point); item >= 0)
        {
            pressed_ = items_[item].window;
            SetCapture(window_); // until it is released, the thumbnail neither closes nor changes
        }
        return 0;

    case WM_CAPTURECHANGED:
        pressed_ = nullptr;
        return 0;

    case WM_LBUTTONUP:
    case WM_MBUTTONUP:
    {
        const int item = itemAt(point);
        const HWND pressed = pressed_;
        if (pressed)
            ReleaseCapture();
        if (item < 0 || (message == WM_LBUTTONUP && items_[item].window != pressed))
            return 0;
        const HWND window = items_[item].window;
        if (message == WM_MBUTTONUP || PtInRect(&items_[item].close, point))
            shell.close(window);
        else
            shell.raise(window);
        return 0;
    }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

void Popup::paint(HDC target, const RECT& dirty)
{
    Canvas canvas(target, dirty);
    const Theme& theme = shell.theme();
    RECT all;
    GetClientRect(window_, &all);

    if (items_.empty())
    {
        canvas.fill(all, theme.dark ? RGB(118, 118, 118) : RGB(204, 204, 204));
        InflateRect(&all, -1, -1);
        canvas.fill(all, theme.dark ? RGB(43, 43, 43) : RGB(242, 242, 242));
        // Tray texts can have several lines.
        const int lines = 1 + static_cast<int>(std::count(label_.begin(), label_.end(), L'\n')), lineHeight = height(all) / lines;
        size_t start = 0;
        for (int i = 0; i < lines; i++)
        {
            const size_t end = std::min(label_.find(L'\n', start), label_.size());
            const RECT line{all.left + scale(6), all.top + i * lineHeight, all.right, all.top + (i + 1) * lineHeight};
            canvas.text(label_.substr(start, end - start), line, textFont_, theme.text, DT_LEFT);
            start = end + 1;
        }
        return;
    }

    canvas.fill(all, background_);
    for (int i = 0; i < static_cast<int>(items_.size()); i++)
    {
        const Item& item = items_[i];
        const bool hovered = i == hover_;
        if (hovered || item.window == shell.tasks().active())
            canvas.fill(item.area, theme.highlight, hovered ? 38 : 20);
        const int icon = scale(SmallIcon), top = item.area.top + (scale(asList_ ? ListRow : TitleHeight) - icon) / 2;
        canvas.image(icon_, item.area.left + scale(Padding), top, icon);
        const RECT title{item.area.left + scale(2 * Padding) + icon, item.area.top, hovered ? item.close.left : item.area.right - scale(Padding),
                         item.area.top + scale(asList_ ? ListRow : TitleHeight)};
        canvas.text(windowTitle(item.window), title, textFont_, theme.text, DT_LEFT | DT_END_ELLIPSIS);
        if (hovered)
        {
            if (onClose_)
                canvas.fill(item.close, RGB(232, 17, 35));
            canvas.text(CloseGlyph, item.close, iconFont_, onClose_ ? RGB(255, 255, 255) : theme.text);
        }
    }
}
