// The days the calendar shows for a month.
#pragma once
#include <array>

struct CalendarDay
{
    int year, month, day;
    bool operator==(const CalendarDay&) const = default;
};

/// The six weeks shown for a month, with the days of the neighboring months that complete them.
/// firstWeekday is the day the week starts on: 0 is Sunday.
std::array<CalendarDay, 42> monthDays(int year, int month, int firstWeekday);
