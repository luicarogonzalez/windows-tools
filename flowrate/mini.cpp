#include "mini.h"

#include <windowsx.h>

#include <bit>

namespace
{
constexpr wchar_t WindowClass[] = L"FlowrateMini";
constexpr int CellWidth = 86, CellHeight = 50, RowHeight = 28, RowWidth = 168, Padding = 8;
} // namespace

void MiniWindow::show()
{
    if (window_) return;
    WNDCLASSEXW type{sizeof type};
    type.style = CS_DBLCLKS;
    type.lpfnWndProc = windowProc;
    type.hInstance = app_.instance();
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = WindowClass;
    RegisterClassExW(&type);
    dpi_ = static_cast<int>(GetDpiForSystem());
    // Never activates: it neither takes the keyboard away from the game nor appears on the taskbar.
    CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, WindowClass, AppName, WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, app_.instance(), this);
    if (!window_) return;
    readings_ = app_.engine.readings();
    update();
    ShowWindow(window_, SW_SHOWNOACTIVATE);
}

void MiniWindow::hide()
{
    if (window_) DestroyWindow(window_);
}

void MiniWindow::update()
{
    if (!window_) return;
    const MiniSettings& mini = app_.settings.mini;
    const int count = std::popcount(mini.metrics);
    const int width = px(mini.vertical ? RowWidth : count * CellWidth + Padding * 2);
    const int height = px(mini.vertical ? count * RowHeight + Padding * 2 : CellHeight);

    // If the monitor it was on no longer exists, it goes back to the corner of the primary screen.
    RECT place{mini.x, mini.y, mini.x + width, mini.y + height};
    if (mini.x == INT_MIN || !MonitorFromRect(&place, MONITOR_DEFAULTTONULL))
    {
        RECT work;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        place.left = work.right - width - px(20);
        place.top = work.top + px(20);
    }
    SetLayeredWindowAttributes(window_, 0, static_cast<BYTE>(mini.opacity * 255 / 100), LWA_ALPHA);
    SetWindowPos(window_, mini.onTop ? HWND_TOPMOST : HWND_NOTOPMOST, place.left, place.top, width, height, SWP_NOACTIVATE);
    SetWindowRgn(window_, CreateRoundRectRgn(0, 0, width + 1, height + 1, px(12), px(12)), TRUE);
    InvalidateRect(window_, nullptr, FALSE);
}

void MiniWindow::onReadings(const Readings& readings)
{
    readings_ = readings;
    if (window_) InvalidateRect(window_, nullptr, FALSE);
}

void MiniWindow::paint()
{
    PAINTSTRUCT paint;
    const HDC target = BeginPaint(window_, &paint);
    RECT client;
    GetClientRect(window_, &client);
    if (canvas_.resize(client.right, client.bottom))
    {
        const Theme& theme = app_.theme;
        const MiniSettings& mini = app_.settings.mini;
        canvas_.fill(theme.side);
        const HFONT label = makeFont(px(11), FW_NORMAL), number = makeFont(px(17), FW_SEMIBOLD);
        int at = px(Padding);
        for (int i = 0; i < MetricCount; i++)
        {
            const Metric metric = static_cast<Metric>(i);
            if (!(mini.metrics & bit(metric))) continue;
            const Shown shown = ::show(metric, readings_[metric], app_.settings.fahrenheit);
            const std::wstring caption = std::wstring(info(metric).shortName) + L" " + shown.unit;
            if (mini.vertical)
            {
                const RECT row{px(12), at, client.right - px(12), at + px(RowHeight)};
                canvas_.text(caption, row, label, theme.dim);
                canvas_.text(shown.number, row, number, theme.text, DT_RIGHT | DT_VCENTER);
                at += px(RowHeight);
            }
            else
            {
                canvas_.text(caption, {at, px(6), at + px(CellWidth), px(21)}, label, theme.dim, DT_CENTER | DT_VCENTER);
                canvas_.text(shown.number, {at, px(20), at + px(CellWidth), px(45)}, number, theme.text, DT_CENTER | DT_VCENTER);
                at += px(CellWidth);
            }
        }
        DeleteObject(label);
        DeleteObject(number);
        BitBlt(target, 0, 0, client.right, client.bottom, canvas_.dc(), 0, 0, SRCCOPY);
    }
    EndPaint(window_, &paint);
}

LRESULT CALLBACK MiniWindow::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto self = reinterpret_cast<MiniWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<MiniWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT MiniWindow::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_PAINT: paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: return HTCAPTION; // can be dragged from anywhere
    case WM_NCLBUTTONDBLCLK: PostMessageW(app_.window(), WM_COMMAND, 1, 0); return 0;
    case WM_NCRBUTTONUP:
    {
        const int chosen = app_.menu(app_.window(), {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, {L"Open Flowrate", L"Vertical", L"Always on top", L"", L"Hide"},
                                     [this](int i) { return i == 1 ? app_.settings.mini.vertical : i == 2 && app_.settings.mini.onTop; });
        if (chosen == 0) PostMessageW(app_.window(), WM_COMMAND, 1, 0);
        if (chosen == 1) app_.settings.mini.vertical = !app_.settings.mini.vertical;
        if (chosen == 2) app_.settings.mini.onTop = !app_.settings.mini.onTop;
        if (chosen == 1 || chosen == 2) app_.changed();
        if (chosen == 4) PostMessageW(app_.window(), WM_COMMAND, 2, 0); // it cannot be destroyed from its own message
        return 0;
    }
    case WM_EXITSIZEMOVE:
    {
        RECT place;
        GetWindowRect(window_, &place);
        app_.settings.mini.x = place.left;
        app_.settings.mini.y = place.top;
        app_.changed();
        return 0;
    }
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        update();
        return 0;
    case WM_DESTROY:
        window_ = nullptr;
        canvas_.release();
        return 0;
    default: return DefWindowProcW(window_, message, wParam, lParam);
    }
}
