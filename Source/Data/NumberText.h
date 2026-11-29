#pragma once

#include <cmath>
#include <cstring>
#include <locale>
#include <sstream>
#include <string>

// Locale-independent number text for saved data. std::to_chars / from_chars for doubles would do the same,
// but Apple's library has them only from macOS 13.3 and 26.0, and SKIFT runs from macOS 11.
namespace NumberText
{
// Shortest text that reads back to the same double, always with '.' as the decimal point
inline std::string shortest(double value)
{
    std::string text;
    for (int precision = 1; precision <= 17; ++precision)
    {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out.precision(precision);
        out << value;
        text = out.str();

        std::istringstream in(text);
        in.imbue(std::locale::classic());
        double back = 0.0;
        if ((in >> back) && back == value)
            break;
    }
    return text;
}

// A plain decimal number and nothing else: optional '-', digits with an optional fraction, an optional
// exponent. No spaces, '+', hex, "inf" or "nan" (the same text std::from_chars accepts, minus those words).
inline bool isPlainNumber(const char* begin, const char* end) noexcept
{
    const char* p = begin;
    if (p != end && *p == '-')
        ++p;
    int digits = 0;
    while (p != end && *p >= '0' && *p <= '9') { ++p; ++digits; }
    if (p != end && *p == '.')
    {
        ++p;
        while (p != end && *p >= '0' && *p <= '9') { ++p; ++digits; }
    }
    if (digits == 0)
        return false;
    if (p != end && (*p == 'e' || *p == 'E'))
    {
        ++p;
        if (p != end && (*p == '+' || *p == '-'))
            ++p;
        int exponentDigits = 0;
        while (p != end && *p >= '0' && *p <= '9') { ++p; ++exponentDigits; }
        if (exponentDigits == 0)
            return false;
    }
    return p == end;
}

// Strict reading: the whole text is one plain, finite number
inline bool read(const char* begin, const char* end, double& value)
{
    if (! isPlainNumber(begin, end))
        return false;
    std::istringstream in(std::string(begin, end));
    in.imbue(std::locale::classic());
    double parsed = 0.0;
    if (! (in >> parsed) || ! std::isfinite(parsed))
        return false;
    value = parsed;
    return true;
}
} // namespace NumberText
