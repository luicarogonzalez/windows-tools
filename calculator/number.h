#pragma once
#include <cstdint>
#include <string>

/// An error shown to the person using the calculator.
struct CalcError
{
    const wchar_t* message;
    bool incomplete = false; // the expression is fine so far but its end is missing, for example "5+"
};

/// Decimal floating-point number, with 55 to 63 digits. Its value is ± Σ limb[i] · Base^(exponent - i).
/// Decimals are stored as they are (0.1 is 0.1), unlike double.
struct Number
{
    static constexpr int Limbs = 7;
    static constexpr uint32_t Base = 1'000'000'000;

    bool negative = false;
    bool exact = true; // false if digits were lost at some step, as in 1/3
    int exponent = 0;
    uint32_t limb[Limbs]{}; // limb[0] is only 0 if the number is 0

    Number() = default;
    Number(uint32_t value);

    /// The digits form an integer that is multiplied by 10^power.
    static Number fromDigits(std::string digits, int power, bool negative = false);

    /// The reverse: digits without extra zeros at either end. Zero gives "0".
    std::string digits(int& power) const;

    bool isZero() const { return limb[0] == 0; }
    bool isInteger() const;
    Number rounded(int digitCount) const;
    Number floor() const;
    double toDouble() const;
    Number operator-() const;
};

Number operator+(const Number& a, const Number& b);
Number operator-(const Number& a, const Number& b);
Number operator*(const Number& a, const Number& b);
Number operator/(const Number& a, const Number& b);
bool operator==(const Number& a, const Number& b);

/// Addition that gives 0 when only rounding leftovers remain, as in 1/3·3 - 1.
Number addClean(const Number& a, const Number& b);

Number modulo(const Number& a, const Number& b);
Number power(const Number& base, const Number& exponent);
Number factorial(const Number& value);
Number squareRoot(const Number& value);
Number exponential(const Number& value);
Number naturalLog(const Number& value);
Number decimalLog(const Number& value);

const Number& pi();
Number sine(const Number& angle, bool degrees);
Number cosine(const Number& angle, bool degrees);
Number tangent(const Number& angle, bool degrees);
Number arcSine(const Number& value, bool degrees);
Number arcCosine(const Number& value, bool degrees);
Number arcTangent(const Number& value, bool degrees);
