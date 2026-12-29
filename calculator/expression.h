#pragma once
#include "number.h"

#include <string>
#include <string_view>
#include <vector>

/// Marks the regional settings use to write numbers.
struct NumberStyle
{
    wchar_t decimal = L'.';
    wchar_t group = L',';
};

/// A value already shown, with the digits that did not fit on screen. If its text appears again in an
/// expression, the full value is used: that way 1/3 = and then × 3 = gives 1 and not 0.9999999999999999.
struct KnownValue
{
    std::wstring text;
    Number value;
};

struct EvaluationContext
{
    NumberStyle style;
    bool degrees = true;
    std::vector<KnownValue> known; // the last one wins
};

/// Evaluates the expression or throws CalcError.
Number evaluate(std::wstring_view expression, const EvaluationContext& context);

/// Up to 32 digits if the number is exact; otherwise, 16.
std::wstring format(const Number& value, NumberStyle style, bool grouped);

/// Where the last complete value of an unfinished expression starts: in "2+sin(30)" it is 2. Returns
/// the length of the text if it does not end in a value.
size_t lastOperandStart(std::wstring_view expression, NumberStyle style);

/// Whether the '-' at that position is a sign and not a subtraction.
bool isSign(std::wstring_view expression, size_t position);
