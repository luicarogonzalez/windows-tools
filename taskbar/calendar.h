// What the clock opens: the time with seconds, the date and a month calendar.
#pragma once
#include "panel.h"

class Calendar : public Panel
{
public:
    /// Goes back to the current month and opens or closes it.
    void toggleToday(const RECT& anchor, int dpi, COLORREF background);

private:
    SIZE measure() override;
    void paint(Canvas& canvas) override;
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) override;
    void closed() override;

    RECT arrow(bool next) const;
    void moveMonth(int months);

    int year_ = 2000, month_ = 1;
};
