// Tests for the calculation engine. Without arguments it runs the cases below; with "-" it reads expressions
// from the input, one per line, and writes the results.
#include "expression.h"

#include <cstdio>
#include <iostream>
#include <string>

namespace
{
struct Case
{
    const wchar_t* expression;
    const wchar_t* expected; // if it starts with '!', the beginning of the error message
};

constexpr Case Cases[] = {
    {L"0.1+0.2", L"0.3"}, {L"0.1+0.2-0.3", L"0"}, {L"2+3×4", L"14"}, {L"(2+3)×4", L"20"}, {L"10-4-3", L"3"},
    {L"100÷7÷2", L"7.142857142857143"}, {L"1/3", L"0.3333333333333333"}, {L"1/3×3", L"1"}, {L"1/3*3-1", L"0"},
    {L"2/3", L"0.6666666666666667"}, {L"1÷8", L"0.125"}, {L"999999999999×999999999999", L"999,999,999,998,000,000,000,001"},
    {L"2^64", L"18,446,744,073,709,551,616"}, {L"2^10", L"1,024"}, {L"2^-1", L"0.5"}, {L"2^3^2", L"512"}, {L"2^0.5", L"1.414213562373095"},
    {L"-2^2", L"-4"}, {L"(-2)^2", L"4"}, {L"(-2)²", L"4"}, {L"(-8)^3", L"-512"}, {L"(-8)^0.5", L"!Undefined"}, {L"0^0", L"1"},
    {L"0^-1", L"!Cannot divide"}, {L"5--3", L"8"}, {L"5×-3", L"-15"}, {L"+5", L"5"}, {L"1E100+1-1E100", L"0"}, {L"1E30+1-1E30", L"1"},
    {L"√9", L"3"}, {L"√(2)²", L"2"}, {L"√2×√2", L"2"}, {L"√(4)-2", L"0"}, {L"√0.0001", L"0.01"}, {L"√(1E-10)", L"0.00001"}, {L"√(-1)", L"!Undefined"},
    {L"√(1E9)", L"31,622.77660168379"}, {L"√(1E18)", L"1,000,000,000"}, {L"8^(1/3)", L"2"},
    {L"200+10%", L"220"}, {L"200-10%", L"180"}, {L"200×10%", L"20"}, {L"200÷10%", L"2,000"}, {L"10%", L"0.1"}, {L"100+10%+10%", L"121"},
    {L"100+(10%)", L"100.1"}, {L"100+10%×2", L"100.2"}, {L"50+-10%", L"45"},
    {L"5!", L"120"}, {L"0!", L"1"}, {L"25!", L"15,511,210,043,330,985,984,000,000"}, {L"100!", L"9.332621544394415E+157"}, {L"3!!", L"720"},
    {L"2.5!", L"!Factorial"}, {L"5000!", L"!Number too"}, {L"(1/3×3+1)!", L"2"},
    {L"sin(30)", L"0.5"}, {L"sin 30", L"0.5"}, {L"sen(30)", L"0.5"}, {L"sin(30)^2", L"0.25"}, {L"cos(60)", L"0.5"}, {L"cos(90)", L"0"}, {L"tan(45)", L"1"},
    {L"tan(90)", L"!Undefined"}, {L"sin(180)", L"0"}, {L"sin(-30)", L"-0.5"}, {L"cos(1E6)", L"0.1736481776669303"}, {L"sin(720)", L"0"},
    {L"asin(0.5)", L"30"}, {L"asin(1)", L"90"}, {L"acos(-1)", L"180"}, {L"acos(0.5)", L"60"}, {L"atan(1)", L"45"}, {L"asin(2)", L"!Undefined"},
    {L"atan(1E300)", L"90"}, {L"acos(1)", L"0"},
    {L"ln(e)", L"1"}, {L"ln(ℯ^5)", L"5"}, {L"log(1000)", L"3"}, {L"log(0.001)", L"-3"}, {L"log(2)", L"0.3010299956639812"}, {L"ln(0)", L"!Logarithm"},
    {L"ln(1)", L"0"}, {L"exp(1)", L"2.718281828459045"}, {L"exp(0)", L"1"}, {L"ln(1.0000001)", L"0.00000009999999500000033"},
    {L"2π", L"6.283185307179586"}, {L"2pi", L"6.283185307179586"}, {L"3(4+1)", L"15"}, {L"(2)(3)", L"6"}, {L"(2)3", L"6"}, {L"2sin(30)", L"1"}, {L"2√9", L"6"},
    {L"6÷2(1+2)", L"9"}, {L"17 mod 5", L"2"}, {L"-7 mod 3", L"2"}, {L"5.5mod2", L"1.5"}, {L"5 mod 0", L"!Cannot divide"}, {L"abs(-5)", L"5"},
    {L"3x4", L"12"}, {L"1/0", L"!Cannot divide"}, {L"0/5", L"0"}, {L"5+", L"!Incomplete"}, {L"(", L"!Incomplete"}, {L"(5+3", L"8"},
    {L"5)", L"!Unmatched"}, {L"2 3", L"!Missing operator"}, {L"hello", L"!Invalid"}, {L"()", L"!Invalid"}, {L"5×÷3", L"!Invalid"},
    {L"1.5E+3", L"1,500"}, {L"1.5e-3", L"0.0015"}, {L"2e3", L"2,000"}, {L"2e", L"5.43656365691809"}, {L"1E", L"!Incomplete"},
    {L"1E40", L"1E+40"}, {L"1E-9", L"0.000000001"}, {L"1E-20", L"1E-20"}, {L"1E9000×1E9000", L"!Number too"}, {L"1E99999999", L"!Number too"}, {L"1E-9000×1E-9000", L"0"},
    {L"1,234.56", L"1,234.56"}, {L"1,234", L"1,234"}, {L"1,234,567", L"1,234,567"}, {L"1.234.567,89", L"1,234,567.89"}, {L"1,5", L"1.5"},
    {L"0,125", L"0.125"}, {L"1.2.3", L"!A number has"}, {L".5", L"0.5"}, {L"5.", L"5"}, {L".", L"!Incomplete"},
    {L"123456789012345678901234567890", L"123,456,789,012,345,678,901,234,567,890"}, {L"1.1^20", L"6.72749994932560009201"},
    {L"2^0.5^2", L"1.189207115002721"}, {L"1.0000000001^1E10", L"2.718281828323131"}, {L"9.99999999999999999", L"9.99999999999999999"},
};

struct OperandCase
{
    std::wstring_view text;
    size_t start;
};

constexpr OperandCase OperandCases[] = {
    {L"9", 0}, {L"2+9", 2}, {L"2+9.5%", 2}, {L"2+sin(30)", 2}, {L"2×√(9)", 2}, {L"3+(1+(2))", 2}, {L"2+", 2}, {L"", 0},
    {L"2×1.5E+20", 2}, {L"7π", 1}, {L"2+)", 2 + 1}, {L"5-3", 2}, {L"1E-5", 0},
};

int failures = 0;

void fail(std::wstring_view what, std::wstring_view expected, std::wstring_view actual)
{
    failures++;
    std::wcout << L"FAILED " << what << L"\n  expected: " << expected << L"\n  actual:   " << actual << std::endl;
}

std::wstring run(std::wstring_view expression, const EvaluationContext& context)
{
    try
    {
        return format(evaluate(expression, context), context.style, true);
    }
    catch (const CalcError& error)
    {
        return std::wstring(L"!") + error.message;
    }
}
}

int main(int argc, char**)
{
    EvaluationContext context;
    if (argc > 1)
    {
        for (std::string line; std::getline(std::cin, line);)
        {
            for (wchar_t c : run(std::wstring(line.begin(), line.end()), context))
                std::cout << (c < 128 ? static_cast<char>(c) : '?');
            std::cout << '\n';
        }
        return 0;
    }

    std::wcout.imbue(std::locale(""));
    for (const Case& test : Cases)
    {
        std::wstring actual = run(test.expression, context), expected = test.expected;
        if (expected[0] == L'!' ? !actual.starts_with(expected) : actual != expected)
            fail(test.expression, expected, actual);
    }

    for (const OperandCase& test : OperandCases)
        if (size_t start = lastOperandStart(test.text, context.style); start != test.start)
            fail(test.text, std::to_wstring(test.start), std::to_wstring(start));

    // The previous result keeps the digits that are not shown.
    Number third = evaluate(L"1/3", context);
    context.known.push_back({format(third, context.style, false), third});
    if (std::wstring actual = run(L"0.3333333333333333×3", context); actual != L"1")
        fail(L"known value", L"1", actual);

    EvaluationContext commaStyle{{L',', L'.'}, false, {}};
    for (const Case& test : {Case{L"1234,5+0,5", L"1.235"}, Case{L"1.234", L"1.234"}, Case{L"1.5", L"1,5"}, Case{L"1,234", L"1,234"},
                             Case{L"sin(π)", L"0"}, Case{L"cos(π/3)", L"0,5"}, Case{L"tan(π/2)", L"!Undefined"}, Case{L"asin(1)", L"1,570796326794897"},
                             Case{L"sin(1000000)", L"-0,349993502171293"}})
    {
        std::wstring actual = run(test.expression, commaStyle), expected = test.expected;
        if (expected[0] == L'!' ? !actual.starts_with(expected) : actual != expected)
            fail(test.expression, expected, actual);
    }

    std::wcout << (failures == 0 ? L"All tests passed" : L"Some tests failed") << std::endl;
    return failures == 0 ? 0 : 1;
}
