#include "panel.h"

#include <algorithm>

namespace
{
constexpr wchar_t PanelClass[] = L"TaskbarPanel";
}

bool Panel::create(HINSTANCE instance, const wchar_t* title)
{
    WNDCLASSEXW type{sizeof type};
    type.style = CS_DBLCLKS;
    type.lpfnWndProc = windowProc;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = PanelClass;
    RegisterClassExW(&type); // fails harmlessly if another panel already registered it
    return CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, PanelClass, title, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, this) != nullptr;
}

void Panel::toggle(const RECT& anchor, int dpi, COLORREF background)
{
    if (visible_)
        return hide();
    anchor_ = anchor;
    dpi_ = dpi;
    background_ = background;
    previous_ = GetForegroundWindow();
    visible_ = true;
    update();
    if (visible_)
        SetForegroundWindow(window_);
}

void Panel::hide()
{
    if (!visible_)
        return;
    visible_ = false;
    const bool wasActive = GetForegroundWindow() == window_;
    ShowWindow(window_, SW_HIDE);
    if (wasActive)
        SetForegroundWindow(previous_);
    closed();
}

void Panel::update()
{
    if (!visible_)
        return;
    const SIZE size = measure();
    if (size.cx <= 0 || size.cy <= 0)
        return hide();
    MONITORINFO monitor{sizeof monitor};
    GetMonitorInfoW(MonitorFromRect(&anchor_, MONITOR_DEFAULTTONEAREST), &monitor);
    const int leftmost = monitor.rcMonitor.left, rightmost = std::max<int>(leftmost, monitor.rcMonitor.right - size.cx);
    const int left = std::clamp<int>((anchor_.left + anchor_.right - size.cx) / 2, leftmost, rightmost);
    SetWindowPos(window_, HWND_TOPMOST, left, anchor_.top - size.cy, size.cx, size.cy, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    redraw();
}

void Panel::trackLeave()
{
    TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, window_, 0};
    TrackMouseEvent(&track);
}

LRESULT Panel::handle(UINT message, WPARAM wParam, LPARAM lParam) { return DefWindowProcW(window_, message, wParam, lParam); }

LRESULT CALLBACK Panel::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE)
    {
        Panel* created = static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        created->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
    }
    Panel* panel = reinterpret_cast<Panel*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!panel)
        return DefWindowProcW(window, message, wParam, lParam);

    RECT all;
    GetClientRect(window, &all);
    switch (message)
    {
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE)
            panel->hide();
        return 0;

    case WM_KEYDOWN:
        if (wParam != VK_ESCAPE)
            break;
        panel->hide();
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT:
    {
        PAINTSTRUCT info;
        HDC dc = BeginPaint(window, &info);
        if (!IsRectEmpty(&info.rcPaint))
        {
            Canvas canvas(dc, info.rcPaint);
            canvas.fill(all, panel->background_);
            panel->paint(canvas);
        }
        EndPaint(window, &info);
        return 0;
    }

    case WM_PRINTCLIENT:
    {
        Canvas canvas(reinterpret_cast<HDC>(wParam), all);
        canvas.fill(all, panel->background_);
        panel->paint(canvas);
        return 0;
    }
    }
    return panel->handle(message, wParam, lParam);
}
