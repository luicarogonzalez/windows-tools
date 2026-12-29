#include "number.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
constexpr int Limbs = Number::Limbs;
constexpr uint32_t Base = Number::Base;
constexpr int LimbDigits = 9;
constexpr int MaxExponent = 1111;   // numbers of up to about 10,000 digits
constexpr int ReliableDigits = 40;  // digits that are still correct after a long calculation

constexpr CalcError TooBig{L"Number too large"};
constexpr CalcError DivisionByZero{L"Cannot divide by zero"};
constexpr CalcError Undefined{L"Undefined"};

/// Builds a number from the first digits of a longer intermediate result.
Number pack(const uint32_t* limbs, int size, int exponent, bool negative, bool exact)
{
    int first = 0;
    while (first < size && limbs[first] == 0)
        first++;

    Number result;
    result.exact = exact;
    if (first == size)
        return result;

    result.exponent = exponent - first;
    if (result.exponent > MaxExponent)
        throw TooBig;
    if (result.exponent < -MaxExponent)
    {
        result.exponent = 0;
        result.exact = false;
        return result;
    }

    result.negative = negative;
    for (int i = first; i < size; i++)
    {
        if (i - first < Limbs)
            result.limb[i - first] = limbs[i];
        else if (limbs[i] != 0)
            result.exact = false;
    }
    return result;
}

int compareMagnitude(const Number& a, const Number& b)
{
    if (a.isZero() || b.isZero())
        return static_cast<int>(b.isZero()) - static_cast<int>(a.isZero());
    if (a.exponent != b.exponent)
        return a.exponent < b.exponent ? -1 : 1;
    for (int i = 0; i < Limbs; i++)
        if (a.limb[i] != b.limb[i])
            return a.limb[i] < b.limb[i] ? -1 : 1;
    return 0;
}

Number absolute(Number value)
{
    value.negative = false;
    return value;
}

Number inexact(Number value)
{
    value.exact = false;
    return value;
}

Number divideSmall(const Number& value, uint32_t divisor)
{
    uint32_t quotient[Limbs + 2];
    uint64_t remainder = 0;
    for (int i = 0; i < Limbs + 2; i++)
    {
        remainder = remainder * Base + (i < Limbs ? value.limb[i] : 0);
        quotient[i] = static_cast<uint32_t>(remainder / divisor);
        remainder %= divisor;
    }
    return pack(quotient, Limbs + 2, value.exponent, value.negative, value.exact && remainder == 0);
}

/// First digits of the number, without its sign and without the Base^exponent scale.
double leading(const Number& value)
{
    return value.limb[0] + value.limb[1] / 1e9 + value.limb[2] / 1e18;
}

/// Approximation used as the starting point for the iterative methods.
Number approximate(double value)
{
    bool negative = value < 0;
    value = std::fabs(value);
    if (value == 0)
        return {};

    int exponent = 0;
    for (; value >= Base; value /= Base)
        exponent++;
    for (; value < 1; value *= Base)
        exponent--;

    uint32_t limbs[3];
    for (uint32_t& limb : limbs)
    {
        limb = static_cast<uint32_t>(value);
        value = (value - limb) * Base;
    }
    return pack(limbs, 3, exponent, negative, false);
}

double log10Magnitude(const Number& value)
{
    return std::log10(leading(value)) + value.exponent * static_cast<double>(LimbDigits);
}

/// If the computed value is really a shorter, exact one, returns that one. check says whether it is.
template <typename Check>
Number preferExact(const Number& value, bool inputsExact, Check check)
{
    if (inputsExact)
    {
        Number candidate = value.rounded(50);
        candidate.exact = true;
        if (check(candidate))
            return candidate;
    }
    return inexact(value);
}

const Number& ln10()
{
    static const Number value = inexact(Number::fromDigits(
        "2302585092994045684017991454684364207601101488628772976033327900967572609677352480235997205", -90));
    return value;
}

bool isNegligible(const Number& term, const Number& sum)
{
    return term.isZero() || term.exponent < sum.exponent - Limbs;
}

/// Taylor series of sine (first = x) or cosine (first = 1) for small angles, in radians.
Number alternatingSeries(const Number& first, const Number& x, uint32_t n)
{
    Number square = x * x, term = first, sum = first;
    while (true)
    {
        term = -divideSmall(term * square, n * (n + 1));
        if (isNegligible(term, sum))
            return x.isZero() ? sum : inexact(sum);
        sum = sum + term;
        n += 2;
    }
}

/// Sine of the angle plus as many quarter turns as requested.
Number sineShifted(const Number& angle, bool degrees, int quarterTurns)
{
    if (angle.exponent > 3) // from 10^36 on there are no digits left to know where in the turn it falls
        throw TooBig;

    const Number quarter = degrees ? Number(90) : divideSmall(pi(), 2);
    Number turns = (angle / quarter + Number::fromDigits("5", -1)).floor();
    Number rest = addClean(angle, -(turns * quarter));
    if (degrees)
        rest = divideSmall(rest * pi(), 180);

    int quadrant = (static_cast<int>(modulo(turns, 4).toDouble()) + quarterTurns) % 4;
    Number value = quadrant % 2 == 0 ? alternatingSeries(rest, rest, 2) : alternatingSeries(1, rest, 1);
    return quadrant < 2 ? value : -value;
}

Number fromRadians(const Number& radians, bool degrees)
{
    return degrees ? radians * 180 / pi() : radians;
}

Number arcTangentRadians(const Number& value)
{
    if (value.isZero())
        return value;

    // Starts from the double approximation t. What is missing is atan((x·cos t - sin t) / (cos t + x·sin t)),
    // so small that three terms of the series are enough.
    double start = value.exponent > 30 ? (value.negative ? -1.5707963267948966 : 1.5707963267948966)
                                       : std::atan(value.toDouble());
    if (start == 0)
        return inexact(value);
    Number t = approximate(start);
    Number s = alternatingSeries(t, t, 2), c = alternatingSeries(1, t, 1);
    Number delta = (value * c - s) / (c + value * s);
    Number square = delta * delta;
    Number correction = delta * (Number(1) - divideSmall(square, 3) + divideSmall(square * square, 5));
    return inexact(t + correction);
}
}

Number::Number(uint32_t value)
{
    uint32_t limbs[] = {value / Base, value % Base};
    *this = pack(limbs, 2, 1, false, true);
}

Number Number::fromDigits(std::string digits, int power, bool negative)
{
    int extra = ((power % LimbDigits) + LimbDigits) % LimbDigits;
    digits.append(extra, '0');
    power -= extra;
    digits.insert(0, (LimbDigits - digits.size() % LimbDigits) % LimbDigits, '0');

    std::vector<uint32_t> limbs;
    for (size_t i = 0; i < digits.size(); i += LimbDigits)
    {
        uint32_t limb = 0;
        for (int j = 0; j < LimbDigits; j++)
            limb = limb * 10 + static_cast<uint32_t>(digits[i + j] - '0');
        limbs.push_back(limb);
    }
    int size = static_cast<int>(limbs.size());
    return pack(limbs.data(), size, power / LimbDigits + size - 1, negative, true);
}

std::string Number::digits(int& power) const
{
    power = 0;
    if (isZero())
        return "0";

    std::string text;
    for (uint32_t value : limb)
    {
        char group[LimbDigits];
        for (int i = LimbDigits - 1; i >= 0; i--, value /= 10)
            group[i] = static_cast<char>('0' + value % 10);
        text.append(group, LimbDigits);
    }
    size_t last = text.find_last_not_of('0');
    power = (exponent - Limbs + 1) * LimbDigits + static_cast<int>(text.size() - 1 - last);
    text.resize(last + 1);
    return text.substr(text.find_first_not_of('0'));
}

Number Number::rounded(int digitCount) const
{
    int power;
    std::string text = digits(power);
    int dropped = static_cast<int>(text.size()) - digitCount;
    if (dropped <= 0)
        return *this;

    bool up = text[digitCount] >= '5';
    text.resize(digitCount);
    if (up)
    {
        int i = digitCount - 1;
        while (i >= 0 && text[i] == '9')
            text[i--] = '0';
        if (i >= 0)
            text[i]++;
        else
            text.insert(0, 1, '1');
    }
    return inexact(fromDigits(text, power + dropped, negative));
}

bool Number::isInteger() const
{
    Number value = exact ? *this : rounded(ReliableDigits);
    int power;
    value.digits(power);
    return power >= 0;
}

Number Number::floor() const
{
    Number value = exact ? *this : rounded(ReliableDigits);
    Number whole = value;
    bool hasFraction = false;
    for (int i = 0; i < Limbs; i++)
    {
        if (value.exponent - i >= 0 || value.limb[i] == 0)
            continue;
        hasFraction = true;
        whole.limb[i] = 0;
    }
    if (whole.isZero())
        whole = Number();
    return hasFraction && value.negative ? whole - 1 : whole;
}

double Number::toDouble() const
{
    double value = leading(*this) * std::pow(static_cast<double>(Base), exponent);
    return negative ? -value : value;
}

Number Number::operator-() const
{
    Number result = *this;
    result.negative = !negative && !isZero();
    return result;
}

Number operator+(const Number& first, const Number& second)
{
    bool swap = compareMagnitude(first, second) < 0;
    const Number& a = swap ? second : first; // the one with the larger absolute value
    const Number& b = swap ? first : second;
    bool exact = a.exact && b.exact;
    if (b.isZero())
        return exact ? a : inexact(a);

    int shift = a.exponent - b.exponent;
    if (shift > Limbs)
        return inexact(a);

    constexpr int Size = 2 * Limbs + 1; // the first is left free for the carry
    int64_t sum[Size]{};
    for (int i = 0; i < Limbs; i++)
    {
        sum[1 + i] += a.limb[i];
        sum[1 + i + shift] += a.negative == b.negative ? int64_t{b.limb[i]} : -int64_t{b.limb[i]};
    }

    uint32_t limbs[Size];
    int64_t carry = 0;
    for (int i = Size - 1; i >= 0; i--)
    {
        int64_t value = sum[i] + carry;
        carry = value < 0 ? -1 : value / Base;
        limbs[i] = static_cast<uint32_t>(value - carry * Base);
    }
    return pack(limbs, Size, a.exponent + 1, a.negative, exact);
}

Number operator-(const Number& a, const Number& b)
{
    return a + -b;
}

Number operator*(const Number& a, const Number& b)
{
    uint64_t product[2 * Limbs]{};
    for (int i = 0; i < Limbs; i++)
        for (int j = 0; j < Limbs; j++)
            product[i + j + 1] += uint64_t{a.limb[i]} * b.limb[j]; // up to 7·10^18: fits in 64 bits

    uint32_t limbs[2 * Limbs];
    uint64_t carry = 0;
    for (int i = 2 * Limbs - 1; i >= 0; i--)
    {
        uint64_t value = product[i] + carry;
        limbs[i] = static_cast<uint32_t>(value % Base);
        carry = value / Base;
    }
    return pack(limbs, 2 * Limbs, a.exponent + b.exponent + 1, a.negative != b.negative, a.exact && b.exact);
}

Number operator/(const Number& a, const Number& b)
{
    if (b.isZero())
        throw DivisionByZero;
    if (a.isZero())
        return a;

    // Newton for 1/b: each round doubles the correct digits, starting from double's 16.
    Number divisor = absolute(b);
    divisor.exponent = 0;
    Number inverse = approximate(1 / leading(divisor));
    for (int i = 0; i < 3; i++)
        inverse = inverse + inverse * (Number(1) - divisor * inverse);
    inverse.exponent -= b.exponent;
    inverse.negative = b.negative;

    return preferExact(a * inverse, a.exact && b.exact, [&](const Number& quotient) {
        Number product = quotient * b;
        return product.exact && product == a;
    });
}

bool operator==(const Number& a, const Number& b)
{
    return a.negative == b.negative && compareMagnitude(a, b) == 0;
}

Number addClean(const Number& a, const Number& b)
{
    Number sum = a + b;
    if (!sum.exact && !sum.isZero() && sum.exponent <= std::max(a.exponent, b.exponent) - 5)
        return inexact(Number());
    return sum;
}

Number modulo(const Number& a, const Number& b)
{
    return addClean(a, -(b * (a / b).floor()));
}

Number power(const Number& base, const Number& exponent)
{
    if (exponent.isZero())
        return 1;
    if (base.isZero())
    {
        if (exponent.negative)
            throw DivisionByZero;
        return base;
    }

    double digits = log10Magnitude(base) * exponent.toDouble();
    if (digits > MaxExponent * LimbDigits)
        throw TooBig;
    if (digits < -MaxExponent * LimbDigits)
        return inexact(Number());

    double magnitude = std::fabs(exponent.toDouble());
    if (!exponent.isInteger() || magnitude > 1e15)
    {
        if (base.negative)
            throw Undefined;
        return exponential(exponent * naturalLog(base));
    }

    Number result = 1, square = base;
    for (uint64_t n = static_cast<uint64_t>(magnitude + 0.5);;)
    {
        if (n & 1)
            result = result * square;
        n >>= 1;
        if (n == 0)
            break;
        square = square * square;
    }
    if (exponent.negative)
        result = Number(1) / result;
    return exponent.exact ? result : inexact(result);
}

Number factorial(const Number& value)
{
    if (value.negative || !value.isInteger())
        throw CalcError{L"Factorials only work on positive whole numbers"};
    if (value.toDouble() > 4000)
        throw TooBig;

    Number result = 1;
    uint32_t last = static_cast<uint32_t>(value.toDouble() + 0.5);
    for (uint32_t i = 2; i <= last; i++)
        result = result * i;
    return result;
}

Number squareRoot(const Number& value)
{
    if (value.isZero())
        return value;
    if (value.negative)
        throw Undefined;

    Number scaled = value;
    scaled.exponent = value.exponent & 1; // takes out an even power of Base, whose root is exact
    Number root = approximate(std::sqrt(scaled.toDouble()));
    for (int i = 0; i < 3; i++)
        root = divideSmall(root + scaled / root, 2);
    root.exponent += (value.exponent - scaled.exponent) / 2;

    return preferExact(root, value.exact, [&](const Number& candidate) {
        Number square = candidate * candidate;
        return square.exact && square == value;
    });
}

Number exponential(const Number& value)
{
    if (value.isZero())
        return 1;
    double approximateValue = value.toDouble();
    if (approximateValue > 23100)
        throw TooBig;
    if (approximateValue < -23100)
        return inexact(Number());

    // e^x = 10^k · (e^(r/64))^64, with a small r so that the series ends soon.
    int k = static_cast<int>(std::lround(approximateValue / 2.302585092994046));
    Number shift = ln10() * static_cast<uint32_t>(std::abs(k));
    Number r = divideSmall(value + (k > 0 ? -shift : shift), 64);

    Number term = 1, sum = 1;
    for (uint32_t n = 1;; n++)
    {
        term = divideSmall(term * r, n);
        if (isNegligible(term, sum))
            break;
        sum = sum + term;
    }
    for (int i = 0; i < 6; i++)
        sum = sum * sum;
    return inexact(sum * Number::fromDigits("1", k));
}

Number naturalLog(const Number& value)
{
    if (value.isZero() || value.negative)
        throw CalcError{L"Logarithms only work on positive numbers"};

    int powerOfTen;
    std::string digits = value.digits(powerOfTen);
    int k = powerOfTen + static_cast<int>(digits.size()) - 1;
    if (digits[0] >= '4')
        k++;
    Number mantissa = value * Number::fromDigits("1", -k); // between 0.4 and 4

    // Halley: each round triples the correct digits.
    Number result = approximate(std::log(mantissa.toDouble()));
    for (int i = 0; i < 3; i++)
    {
        Number e = exponential(result);
        result = result + Number(2) * (mantissa - e) / (mantissa + e);
    }
    Number shift = ln10() * static_cast<uint32_t>(std::abs(k));
    return k == 0 ? result : result + (k > 0 ? shift : -shift);
}

Number decimalLog(const Number& value)
{
    int k = 0;
    if (value.exact && !value.negative && value.digits(k) == "1")
        return k < 0 ? -Number(static_cast<uint32_t>(-k)) : Number(static_cast<uint32_t>(k));
    return naturalLog(value) / ln10();
}

const Number& pi()
{
    static const Number value = inexact(Number::fromDigits(
        "314159265358979323846264338327950288419716939937510582097494459230781640628620899", -80));
    return value;
}

Number sine(const Number& angle, bool degrees)
{
    return sineShifted(angle, degrees, 0);
}

Number cosine(const Number& angle, bool degrees)
{
    return sineShifted(angle, degrees, 1);
}

Number tangent(const Number& angle, bool degrees)
{
    Number c = cosine(angle, degrees);
    if (c.isZero())
        throw Undefined;
    return sine(angle, degrees) / c;
}

Number arcSine(const Number& value, bool degrees)
{
    Number rest = addClean(1, -(value * value));
    if (rest.negative)
        throw Undefined;
    if (rest.isZero())
    {
        Number right = degrees ? Number(90) : divideSmall(pi(), 2);
        return value.negative ? -right : right;
    }
    return fromRadians(arcTangentRadians(value / squareRoot(rest)), degrees);
}

Number arcCosine(const Number& value, bool degrees)
{
    return addClean(degrees ? Number(90) : divideSmall(pi(), 2), -arcSine(value, degrees));
}

Number arcTangent(const Number& value, bool degrees)
{
    return fromRadians(arcTangentRadians(value), degrees);
}
