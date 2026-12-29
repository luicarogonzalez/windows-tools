#include "month.h"

#include <chrono>

std::array<CalendarDay, 42> monthDays(int year, int month, int firstWeekday)
{
    using namespace std::chrono;
    const sys_days first = std::chrono::year(year) / month / 1;
    const int before = (static_cast<int>(weekday(first).c_encoding()) - firstWeekday + 7) % 7;
    std::array<CalendarDay, 42> days;
    for (int i = 0; i < 42; i++)
    {
        const year_month_day date = first + std::chrono::days(i - before);
        days[i] = {static_cast<int>(date.year()), static_cast<int>(static_cast<unsigned>(date.month())), static_cast<int>(static_cast<unsigned>(date.day()))};
    }
    return days;
}
