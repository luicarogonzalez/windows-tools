#include "curve.h"

#include <algorithm>
#include <cmath>

int dutyAt(const Curve& curve, double temperature)
{
    const double position = (temperature - CurveFirst) / CurveStep;
    if (!(position > 0)) return curve.front(); // also if the temperature is not a number
    if (position >= CurvePoints - 1) return curve.back();
    const int left = static_cast<int>(position);
    return static_cast<int>(std::lround(std::lerp(double(curve[left]), double(curve[left + 1]), position - left)));
}

DutyTable tableFromCurve(const Curve& curve, int minimum)
{
    DutyTable table;
    for (int i = 0; i < TableSize; i++) table[i] = static_cast<uint8_t>(std::clamp(dutyAt(curve, TableFirst + i), minimum, 100));
    table.back() = 100;
    return table;
}

DutyTable tableFromDuty(int duty, int minimum)
{
    constexpr int RampStart = 50, RampEnd = TableFirst + TableSize - 1;
    duty = std::clamp(duty, minimum, 100);
    DutyTable table;
    for (int i = 0; i < TableSize; i++)
    {
        const int over = std::max(0, TableFirst + i - RampStart);
        table[i] = static_cast<uint8_t>(duty + (100 - duty) * over / (RampEnd - RampStart));
    }
    return table;
}
