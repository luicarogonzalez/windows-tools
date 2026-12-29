#include "expression.h"

#include <algorithm>

namespace
{
constexpr int MaxDepth = 100;
constexpr CalcError Incomplete{L"Incomplete expression", true};

enum class Name { Sine, Cosine, Tangent, ArcSine, ArcCosine, ArcTangent, Ln, Log, Exp, Root, Absolute, Pi, E, Modulo };

struct NameEntry
{
    std::wstring_view text;
    Name name;
};

// Names that start the same go from longest to shortest. "sen" and "asen" are the Spanish spellings.
constexpr NameEntry Names[] = {
    {L"arcsin", Name::ArcSine}, {L"arccos", Name::ArcCosine}, {L"arctan", Name::ArcTangent},
    {L"asin", Name::ArcSine}, {L"asen", Name::ArcSine}, {L"acos", Name::ArcCosine}, {L"atan", Name::ArcTangent},
    {L"sin", Name::Sine}, {L"sen", Name::Sine}, {L"cos", Name::Cosine}, {L"tan", Name::Tangent},
    {L"sqrt", Name::Root}, {L"√", Name::Root}, {L"abs", Name::Absolute}, {L"ln", Name::Ln}, {L"log", Name::Log},
    {L"mod", Name::Modulo}, {L"exp", Name::Exp}, {L"pi", Name::Pi}, {L"π", Name::Pi}, {L"ℯ", Name::E}, {L"e", Name::E},
};

bool isDigit(wchar_t c)
{
    return c >= L'0' && c <= L'9';
}

bool isLetter(wchar_t c)
{
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
}

bool isSpace(wchar_t c)
{
    return c == L' ' || c == L'\t' || c == L'\u00A0' || c == L'\u202F';
}

bool isMinus(wchar_t c)
{
    return c == L'-' || c == L'\u2212';
}

bool isPostfix(wchar_t c)
{
    return c == L'%' || c == L'!' || c == L'²' || c == L'³';
}

bool isNumberPart(wchar_t c, NumberStyle style)
{
    return isDigit(c) || c == L'.' || c == L',' || c == style.decimal || (c == style.group && !isSpace(c));
}

class Parser
{
public:
    Parser(std::wstring_view text, const EvaluationContext& context) : text_(text), context_(context) {}

    Number run()
    {
        Number value = sum();
        if (!atEnd())
            throw peek() == L')' ? CalcError{L"Unmatched parenthesis"} : CalcError{L"Invalid expression"};
        return value;
    }

private:
    bool atEnd()
    {
        while (position_ < text_.size() && isSpace(text_[position_]))
            position_++;
        return position_ == text_.size();
    }

    wchar_t peek()
    {
        return atEnd() ? L'\0' : text_[position_];
    }

    bool take(std::wstring_view anyOf)
    {
        if (atEnd() || anyOf.find(text_[position_]) == std::wstring_view::npos)
            return false;
        position_++;
        return true;
    }

    const NameEntry* peekName()
    {
        if (atEnd())
            return nullptr;
        for (const NameEntry& entry : Names)
        {
            std::wstring_view candidate = text_.substr(position_, entry.text.size());
            if (std::equal(candidate.begin(), candidate.end(), entry.text.begin(), entry.text.end(),
                           [](wchar_t a, wchar_t b) { return (a >= L'A' && a <= L'Z' ? a + 32 : a) == b; }))
                return &entry;
        }
        return nullptr;
    }

    Number sum()
    {
        Number left = product();
        while (true)
        {
            bool minus = isMinus(peek());
            if (!minus && peek() != L'+')
                return left;
            position_++;

            Number right = product();
            if (isPercentage_) // 200 + 10% is 220
                right = left * right;
            left = addClean(left, minus ? -right : right);
            isPercentage_ = false;
        }
    }

    Number product()
    {
        Number left = signedValue();
        while (true)
        {
            const NameEntry* name = peekName();
            if (take(L"×*·xX"))
                left = left * signedValue();
            else if (take(L"÷/:"))
                left = left / signedValue();
            else if (name && name->name == Name::Modulo)
            {
                position_ += name->text.size();
                left = modulo(left, signedValue());
            }
            else if (name || peek() == L'(') // 2π, 3(4+1)
                left = left * exponentiation();
            else if (isNumberPart(peek(), context_.style))
            {
                if (text_[position_ - 1] != L')')
                    throw CalcError{L"Missing operator between two numbers"};
                left = left * exponentiation();
            }
            else
                return left;
            isPercentage_ = false;
        }
    }

    Number signedValue()
    {
        if (++depth_ > MaxDepth)
            throw CalcError{L"The expression is too long"};
        bool negative = false;
        while (isMinus(peek()) || peek() == L'+')
            negative ^= isMinus(text_[position_++]);
        Number value = exponentiation();
        depth_--;
        return negative ? -value : value;
    }

    Number exponentiation()
    {
        Number base = postfix();
        if (!take(L"^"))
            return base;
        Number result = power(base, signedValue()); // 2^3^2 is 2^(3^2)
        isPercentage_ = false;
        return result;
    }

    Number postfix()
    {
        Number value = primary();
        isPercentage_ = false;
        while (true)
        {
            if (take(L"%"))
            {
                value = value / 100;
                isPercentage_ = true;
                continue;
            }
            if (take(L"!"))
                value = factorial(value);
            else if (take(L"²"))
                value = value * value;
            else if (take(L"³"))
                value = value * value * value;
            else
                return value;
            isPercentage_ = false;
        }
    }

    Number primary()
    {
        if (atEnd())
            throw Incomplete;
        if (peek() == L'(')
            return parentheses();
        if (isNumberPart(peek(), context_.style))
            return number();

        const NameEntry* name = peekName();
        if (!name || name->name == Name::Modulo)
            throw CalcError{L"Invalid expression"};
        position_ += name->text.size();
        if (name->name == Name::Pi)
            return pi();
        if (name->name == Name::E)
            return exponential(1);

        if (++depth_ > MaxDepth)
            throw CalcError{L"The expression is too long"};
        Number argument = peek() == L'(' ? parentheses() : postfix();
        depth_--;
        return call(name->name, argument);
    }

    Number parentheses()
    {
        position_++;
        Number value = sum();
        if (!take(L")") && !atEnd()) // any missing at the end are taken as closed
            throw CalcError{L"Invalid expression"};
        return value;
    }

    Number call(Name name, const Number& argument) const
    {
        switch (name)
        {
        case Name::Sine: return sine(argument, context_.degrees);
        case Name::Cosine: return cosine(argument, context_.degrees);
        case Name::Tangent: return tangent(argument, context_.degrees);
        case Name::ArcSine: return arcSine(argument, context_.degrees);
        case Name::ArcCosine: return arcCosine(argument, context_.degrees);
        case Name::ArcTangent: return arcTangent(argument, context_.degrees);
        case Name::Ln: return naturalLog(argument);
        case Name::Log: return decimalLog(argument);
        case Name::Exp: return exponential(argument);
        case Name::Root: return squareRoot(argument);
        default: return argument.negative ? -argument : argument;
        }
    }

    Number number()
    {
        size_t start = position_;
        while (position_ < text_.size() && isNumberPart(text_[position_], context_.style))
            position_++;
        std::wstring_view mantissa = text_.substr(start, position_ - start);

        int power = exponentPart();
        std::wstring_view literal = text_.substr(start, position_ - start);
        for (auto known = context_.known.rbegin(); known != context_.known.rend(); ++known)
            if (known->text == literal)
                return known->value;

        size_t decimal = decimalPosition(mantissa);
        std::string digits;
        for (size_t i = 0; i < mantissa.size(); i++)
        {
            if (!isDigit(mantissa[i]))
                continue;
            digits += static_cast<char>(mantissa[i]);
            if (i > decimal)
                power--;
        }
        if (digits.empty())
            throw atEnd() ? Incomplete : CalcError{L"Invalid expression"};
        return Number::fromDigits(digits, power);
    }

    /// Reads the "E+20" in 1.5E+20, if it is there.
    int exponentPart()
    {
        size_t next = position_;
        if (next == text_.size() || (text_[next] != L'e' && text_[next] != L'E'))
            return 0;
        next++;
        bool negative = next < text_.size() && isMinus(text_[next]);
        if (negative || (next < text_.size() && text_[next] == L'+'))
            next++;
        if (next == text_.size() || !isDigit(text_[next]))
        {
            if (next == text_.size() && text_[position_] == L'E')
                throw Incomplete;
            return 0;
        }
        int value = 0;
        for (; next < text_.size() && isDigit(text_[next]); next++)
            value = std::min(value * 10 + (text_[next] - L'0'), 100'000);
        position_ = next;
        return negative ? -value : value;
    }

    /// Decides which of the marks is the decimal one, because a pasted number may come with thousands separators
    /// or written with another regional setting. Returns the length of the text if it has no decimals.
    size_t decimalPosition(std::wstring_view mantissa) const
    {
        auto isMark = [](wchar_t c) { return !isDigit(c); };
        size_t last = mantissa.size();
        size_t marks = 0, sameAsLast = 0;
        for (size_t i = mantissa.size(); i-- > 0;)
        {
            if (!isMark(mantissa[i]))
                continue;
            if (marks++ == 0)
                last = i;
            sameAsLast += mantissa[i] == mantissa[last];
        }
        if (marks == 0)
            return mantissa.size();

        if (sameAsLast == 1 && marks > 1) // 1.234.567,89
            return last;
        if (marks > 1) // 1,234,567: only valid if it separates thousands
        {
            if (sameAsLast == marks && mantissa[last] != context_.style.decimal && mantissa.size() - last == 4)
                return mantissa.size();
            throw CalcError{L"A number has two decimal marks"};
        }
        bool looksGrouped = mantissa[last] == context_.style.group && last >= 1 && last <= 3
            && mantissa[0] != L'0' && mantissa.size() - last == 4;
        return looksGrouped ? mantissa.size() : last;
    }

    std::wstring_view text_;
    const EvaluationContext& context_;
    size_t position_ = 0;
    int depth_ = 0;
    bool isPercentage_ = false; // if the last thing read is a percentage on its own
};

void insertGroups(std::wstring& integer, wchar_t separator)
{
    for (int i = static_cast<int>(integer.size()) - 3; i > 0; i -= 3)
        integer.insert(i, 1, separator);
}
}

Number evaluate(std::wstring_view expression, const EvaluationContext& context)
{
    return Parser(expression, context).run();
}

std::wstring format(const Number& value, NumberStyle style, bool grouped)
{
    constexpr int ExactDigits = 32, RoundedDigits = 16, SafeDigits = 20, SmallestPlain = -8;

    Number shown = value.rounded(ExactDigits);
    int power;
    std::string digits = shown.digits(power);
    // A result with rounding error but few digits, like √2², is really exact.
    bool isComplete = shown.exact || digits.size() <= SafeDigits;
    if (!isComplete)
        digits = shown.rounded(RoundedDigits).digits(power);

    int size = static_cast<int>(digits.size());
    int integerDigits = size + power; // digits to the left of the decimal mark; negative if it starts with zeros
    std::wstring text(digits.begin(), digits.end());
    std::wstring result = shown.negative ? L"-" : L"";

    if (integerDigits > (isComplete ? ExactDigits : RoundedDigits) || integerDigits < SmallestPlain)
    {
        result += text[0];
        if (size > 1)
            result += style.decimal + text.substr(1);
        int exponent = integerDigits - 1;
        return result + L'E' + (exponent < 0 ? L"" : L"+") + std::to_wstring(exponent);
    }

    std::wstring integer = L"0", fraction;
    if (power >= 0)
        integer = text + std::wstring(power, L'0');
    else if (integerDigits > 0)
    {
        integer = text.substr(0, integerDigits);
        fraction = text.substr(integerDigits);
    }
    else
        fraction = std::wstring(-integerDigits, L'0') + text;

    if (grouped)
        insertGroups(integer, style.group);
    result += integer;
    return fraction.empty() ? result : result + style.decimal + fraction;
}

size_t lastOperandStart(std::wstring_view text, NumberStyle style)
{
    size_t end = text.size();
    while (end > 0 && isPostfix(text[end - 1]))
        end--;
    if (end == 0)
        return text.size();

    size_t start = end;
    if (text[end - 1] == L')')
    {
        int depth = 0;
        do
        {
            start--;
            depth += text[start] == L')';
            depth -= text[start] == L'(';
        } while (depth > 0 && start > 0);
        if (depth > 0)
            return text.size();
        while (start > 0 && isLetter(text[start - 1]))
            start--;
        if (start > 0 && text[start - 1] == L'√')
            start--;
        return start;
    }

    auto skipNumber = [&] {
        while (start > 0 && isNumberPart(text[start - 1], style))
            start--;
    };
    skipNumber();
    if (start < end)
    {
        // The exponent in 1.5E+20 is part of the number.
        size_t mark = start;
        if (mark > 0 && (text[mark - 1] == L'+' || isMinus(text[mark - 1])))
            mark--;
        if (mark > 1 && (text[mark - 1] == L'E' || text[mark - 1] == L'e') && isDigit(text[mark - 2]))
        {
            start = mark - 1;
            skipNumber();
        }
        return start;
    }

    wchar_t last = text[end - 1];
    if (last == L'π' || last == L'ℯ')
        return end - 1;
    return text.size();
}

bool isSign(std::wstring_view text, size_t position)
{
    if (!isMinus(text[position]))
        return false;
    while (position > 0 && isSpace(text[position - 1]))
        position--;
    return position == 0 || std::wstring_view(L"+-\u2212×*·÷/:^(").find(text[position - 1]) != std::wstring_view::npos;
}
