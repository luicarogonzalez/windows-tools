#include "calendar.h"
#include "month.h"
#include "shell.h"

namespace
{
constexpr UINT_PTR SecondsTimer = 1;

// Measurements at 96 DPI.
constexpr int Width = 336, HeaderHeight = 116, MonthHeight = 44, WeekdaysHeight = 32, CellWidth = 46, CellHeight = 40, Margin = 7, ArrowSize = 40;
constexpr int Height = HeaderHeight + MonthHeight + WeekdaysHeight + 6 * CellHeight + Margin;

int firstWeekday()
{
    wchar_t value[4] = L"6"; // Windows counts from Monday
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK, value, ARRAYSIZE(value));
    return (value[0] - L'0' + 1) % 7;
}

std::wstring formatted(const SYSTEMTIME& date, const wchar_t* pattern, DWORD flags = 0)
{
    wchar_t text[128] = L"";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, flags, &date, pattern, text, ARRAYSIZE(text), nullptr);
    if (*text)
        CharUpperBuffW(text, 1);
    return text;
}
}

void Calendar::toggleToday(const RECT& anchor, int dpi, COLORREF background)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    year_ = now.wYear;
    month_ = now.wMonth;
    toggle(anchor, dpi, background);
    if (isVisible())
        SetTimer(window(), SecondsTimer, 1000, nullptr); // only while it is open
}

void Calendar::closed() { KillTimer(window(), SecondsTimer); }

SIZE Calendar::measure() { return {scale(Width), scale(Height)}; }

RECT Calendar::arrow(bool next) const
{
    const int right = scale(Width - Margin) - (next ? 0 : scale(ArrowSize)), top = scale(HeaderHeight + (MonthHeight - ArrowSize) / 2);
    return {right - scale(ArrowSize), top, right, top + scale(ArrowSize)};
}

void Calendar::moveMonth(int months)
{
    const int total = year_ * 12 + month_ - 1 + months;
    if (total < 1601 * 12 || total >= 9999 * 12) // the limits of Windows dates
        return;
    year_ = total / 12;
    month_ = total % 12 + 1;
    redraw();
}

LRESULT Calendar::handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message)
    {
    case WM_TIMER:
    {
        const RECT header{0, 0, scale(Width), scale(HeaderHeight)};
        InvalidateRect(window(), &header, FALSE);
        return 0;
    }

    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        for (bool next : {false, true})
            if (const RECT area = arrow(next); PtInRect(&area, point))
                moveMonth(next ? 1 : -1);
        return 0;

    case WM_MOUSEWHEEL:
        moveMonth(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? -1 : 1);
        return 0;

    case WM_KEYDOWN:
        if (wParam == VK_LEFT || wParam == VK_PRIOR)
            moveMonth(-1);
        else if (wParam == VK_RIGHT || wParam == VK_NEXT)
            moveMonth(1);
        return 0;
    }
    return Panel::handle(message, wParam, lParam);
}

void Calendar::paint(Canvas& canvas)
{
    const Theme& theme = shell.theme();
    SYSTEMTIME now;
    GetLocalTime(&now);
    const int left = scale(2 * Margin), right = scale(Width - Margin);

    wchar_t time[64] = L"";
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, nullptr, time, ARRAYSIZE(time));
    canvas.text(time, {left, scale(12), right, scale(68)}, font(scale(44), L"Segoe UI Light"), theme.text, DT_LEFT);
    canvas.text(formatted(now, nullptr, DATE_LONGDATE), {left, scale(70), right, scale(98)}, font(scale(15)), theme.accent, DT_LEFT);
    canvas.fill({0, scale(HeaderHeight) - 1, scale(Width), scale(HeaderHeight)}, theme.highlight, 40);

    SYSTEMTIME shown{};
    shown.wYear = static_cast<WORD>(year_);
    shown.wMonth = static_cast<WORD>(month_);
    shown.wDay = 1;
    canvas.text(formatted(shown, L"MMMM yyyy"), {left, scale(HeaderHeight), right, scale(HeaderHeight + MonthHeight)}, font(scale(15)), theme.text, DT_LEFT);
    canvas.text(L"\uE70E", arrow(false), font(scale(14), GlyphFace), theme.text);
    canvas.text(L"\uE70D", arrow(true), font(scale(14), GlyphFace), theme.text);

    const int first = firstWeekday(), top = scale(HeaderHeight + MonthHeight);
    auto column = [&](int index) { return scale(Margin) + index * scale(CellWidth); };
    for (int i = 0; i < 7; i++)
    {
        wchar_t name[16] = L"";
        const LCTYPE monday = LOCALE_SSHORTESTDAYNAME1;
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, monday + (first + i + 6) % 7, name, ARRAYSIZE(name));
        canvas.text(name, {column(i), top, column(i + 1), top + scale(WeekdaysHeight)}, font(scale(12)), theme.text);
    }
    const std::array<CalendarDay, 42> days = monthDays(year_, month_, first);
    for (int i = 0; i < 42; i++)
    {
        const CalendarDay& day = days[i];
        const int row = top + scale(WeekdaysHeight) + i / 7 * scale(CellHeight);
        const RECT cell{column(i % 7), row, column(i % 7 + 1), row + scale(CellHeight)};
        const bool isToday = day == CalendarDay{now.wYear, now.wMonth, now.wDay};
        if (isToday)
            canvas.fill(cell, theme.accent);
        canvas.text(std::to_wstring(day.day), cell, font(scale(14)), isToday ? RGB(0, 0, 0) : theme.text, DT_CENTER, day.month == month_ || isToday ? 255 : 110);
    }
}
