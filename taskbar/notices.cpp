#include "shell.h"

#include <shellapi.h>

#include <algorithm>

namespace
{
constexpr wchar_t NoticeClass[] = L"TaskbarNotice";
constexpr UINT_PTR CloseTimer = 1;

// Measurements at 96 DPI.
constexpr int Width = 364, Margin = 16, ImageSize = 48, CloseSize = 32, Gap = 12, MaxTextHeight = 96;
}

bool Notices::create(HINSTANCE instance)
{
    WNDCLASSEXW type{sizeof type};
    type.lpfnWndProc = windowProc;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = NoticeClass;
    RegisterClassExW(&type);
    window_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, NoticeClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    return window_ != nullptr;
}

void Notices::show(Notice notice)
{
    // A new one from the same icon replaces the previous one, whether it is on screen or waiting.
    const auto same = std::find_if(queue_.begin(), queue_.end(), [&](const Notice& other) { return other.owner == notice.owner && other.iconId == notice.iconId; });
    const bool wasFirst = queue_.empty() || same == queue_.begin();
    if (same != queue_.end())
        *same = std::move(notice);
    else
        queue_.push_back(std::move(notice));
    if (wasFirst)
        present();
}

void Notices::withdraw(HWND owner, UINT iconId)
{
    const auto found = std::find_if(queue_.begin(), queue_.end(), [&](const Notice& notice) { return notice.owner == owner && notice.iconId == iconId; });
    if (found == queue_.begin() && found != queue_.end())
        finish(NIN_BALLOONHIDE);
    else if (found != queue_.end())
        queue_.erase(found);
}

void Notices::present()
{
    RECT corner{};
    shell.noticeCorner(corner, dpi_);
    const Notice& notice = queue_.front();
    const int textWidth = scale(Width - 3 * Margin - ImageSize);
    const int titleHeight = notice.title.empty() ? 0 : static_cast<int>(textSize(notice.title, font(scale(15), TextFace, FW_SEMIBOLD), textWidth - scale(CloseSize)).cy);
    const int textHeight = std::min<int>(textSize(notice.text, font(scale(15)), textWidth).cy, scale(MaxTextHeight));
    width_ = scale(Width);
    height_ = 2 * scale(Margin) + std::max(scale(ImageSize), titleHeight + textHeight + scale(20));
    SetWindowPos(window_, HWND_TOPMOST, corner.right - width_ - scale(Gap), corner.bottom - height_ - scale(Gap), width_, height_, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(window_, nullptr, FALSE);

    ULONG seconds = 5; // the duration chosen in Ease of Access
    SystemParametersInfoW(SPI_GETMESSAGEDURATION, 0, &seconds, 0);
    SetTimer(window_, CloseTimer, seconds * 1000, nullptr);
    shell.tray().sendNoticeEvent(notice.owner, notice.iconId, NIN_BALLOONSHOW);
}

void Notices::finish(UINT event)
{
    if (queue_.empty())
        return;
    KillTimer(window_, CloseTimer);
    const Notice closed = std::move(queue_.front());
    queue_.pop_front();
    overClose_ = false;
    if (queue_.empty())
        ShowWindow(window_, SW_HIDE);
    else
        present();
    shell.tray().sendNoticeEvent(closed.owner, closed.iconId, event);
}

RECT Notices::closeButton() const { return {width_ - scale(CloseSize), 0, width_, scale(CloseSize)}; }

LRESULT CALLBACK Notices::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    Notices& self = shell.notices();
    return self.window_ == window ? self.handle(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Notices::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    const RECT close = closeButton();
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
        if (!IsRectEmpty(&info.rcPaint) && !queue_.empty())
        {
            Canvas canvas(dc, info.rcPaint);
            paint(canvas);
        }
        EndPaint(window_, &info);
        return 0;
    }

    case WM_PRINTCLIENT:
        if (!queue_.empty())
        {
            Canvas canvas(reinterpret_cast<HDC>(wParam), {0, 0, width_, height_});
            paint(canvas);
        }
        return 0;

    case WM_TIMER:
        if (hovered_) // it does not go away while it is being read
            return 0;
        finish(NIN_BALLOONTIMEOUT);
        return 0;

    case WM_MOUSEMOVE:
    {
        TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, window_, 0};
        TrackMouseEvent(&track);
        const bool over = PtInRect(&close, point);
        if (!hovered_ || over != overClose_)
            InvalidateRect(window_, nullptr, FALSE);
        hovered_ = true;
        overClose_ = over;
        return 0;
    }

    case WM_MOUSELEAVE:
        hovered_ = overClose_ = false;
        InvalidateRect(window_, nullptr, FALSE);
        SetTimer(window_, CloseTimer, 2000, nullptr);
        return 0;

    case WM_LBUTTONUP:
        finish(PtInRect(&close, point) ? NIN_BALLOONTIMEOUT : NIN_BALLOONUSERCLICK);
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

void Notices::paint(Canvas& canvas) const
{
    const Notice& notice = queue_.front();
    const Theme& theme = shell.theme();
    canvas.fill({0, 0, width_, height_}, theme.dark ? RGB(31, 31, 31) : RGB(238, 238, 238));
    if (hovered_)
        canvas.fill({0, 0, width_, height_}, theme.highlight, 13);

    const int margin = scale(Margin), left = 2 * margin + scale(ImageSize), right = width_ - margin;
    canvas.image(notice.image, margin, margin, scale(ImageSize));
    int top = margin - scale(2);
    if (!notice.title.empty())
    {
        const HFONT bold = font(scale(15), TextFace, FW_SEMIBOLD);
        const RECT area{left, top, right - scale(CloseSize), top + textSize(notice.title, bold, right - scale(CloseSize) - left).cy};
        canvas.paragraph(notice.title, area, bold, theme.text);
        top = area.bottom;
    }
    canvas.paragraph(notice.text, {left, top, right, height_ - margin - scale(18)}, font(scale(15)), theme.text, 200);
    canvas.text(notice.source, {left, height_ - margin - scale(16), right, height_ - margin + scale(2)}, font(scale(12)), theme.text, DT_LEFT | DT_END_ELLIPSIS, 150);
    if (hovered_)
        canvas.text(L"\uE8BB", closeButton(), font(scale(10), GlyphFace), theme.text, DT_CENTER, overClose_ ? 255 : 170);
}
