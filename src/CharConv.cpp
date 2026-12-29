/*
 * Copyright (C) Nemirtingas
 * This file is part of the overlay ui project
 *
 * The overlay ui project is free software; you can redistribute it
 * and/or modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * The overlay ui project is distributed in the hope that it will be
 * useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with the overlay ui project; if not, see
 * <http://www.gnu.org/licenses/>.
 */

#include "CharConv.h"

#include <cmath>
#include <ios>
#include <locale>
#include <sstream>

namespace OverlayUi::Details
{

namespace
{

bool IsDigit(char c)
{
    return c >= '0' && c <= '9';
}

// A stream in the classic locale: the decimal point is '.', whatever the locale of the host application.
std::ostringstream ClassicStream()
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    return stream;
}

} // namespace

std::optional<double> ParseDecimal(std::string_view text)
{
    // The grammar is checked here; the stream only converts text that follows it (it would also accept spaces, '+', and stop early).
    size_t i = 0;
    if (i < text.size() && text[i] == '-')
        ++i;
    size_t digits = 0;
    while (i < text.size() && IsDigit(text[i]))
        ++i, ++digits;
    if (i < text.size() && text[i] == '.')
    {
        ++i;
        while (i < text.size() && IsDigit(text[i]))
            ++i, ++digits;
    }
    if (digits == 0)
        return std::nullopt;
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E'))
    {
        ++i;
        if (i < text.size() && (text[i] == '+' || text[i] == '-'))
            ++i;
        size_t exponent = 0;
        while (i < text.size() && IsDigit(text[i]))
            ++i, ++exponent;
        if (exponent == 0)
            return std::nullopt;
    }
    if (i != text.size())
        return std::nullopt;

    std::istringstream stream{std::string(text)};
    stream.imbue(std::locale::classic());
    double value = 0.0;
    stream >> value;
    // A value out of the range of a double fails the stream (std::from_chars reports result_out_of_range).
    if (stream.fail() || !std::isfinite(value))
        return std::nullopt;
    return value;
}

std::string FormatFixed(double value, int decimals)
{
    std::ostringstream stream = ClassicStream();
    stream.setf(std::ios::fixed, std::ios::floatfield);
    stream.precision(decimals < 0 ? 0 : decimals);
    stream << value;
    return stream.str();
}

std::string FormatGeneral(double value, int precision)
{
    std::ostringstream stream = ClassicStream();
    stream.unsetf(std::ios::floatfield);
    stream.precision(precision < 1 ? 1 : precision);
    stream << value;
    return stream.str();
}

std::string FormatShortest(double value)
{
    if (!std::isfinite(value))
        return FormatGeneral(value, 17);

    // The fewest significant digits whose correctly rounded scientific form reads back as the value: "d.ddde+XX".
    std::string scientific;
    for (int digits = 1; digits <= 17; ++digits)
    {
        std::ostringstream stream = ClassicStream();
        stream.setf(std::ios::scientific, std::ios::floatfield);
        stream.precision(digits - 1);
        stream << value;
        scientific                       = stream.str();
        const std::optional<double> back = ParseDecimal(scientific);
        if (back && *back == value)
            break;
    }

    // The same digits in fixed notation, then the shorter of both, as std::to_chars does (fixed on a tie).
    const size_t e       = scientific.find('e');
    const bool negative  = scientific[0] == '-';
    std::string mantissa = scientific.substr(negative ? 1 : 0, e - (negative ? 1 : 0));
    const int exponent   = std::stoi(scientific.substr(e + 1));
    std::string digitsOnly;
    for (char c : mantissa)
        if (c != '.')
            digitsOnly += c;
    const int count = static_cast<int>(digitsOnly.size());

    std::string fixed = negative ? "-" : "";
    if (exponent >= 0)
    {
        if (count - 1 <= exponent)
            fixed += digitsOnly + std::string(static_cast<size_t>(exponent - (count - 1)), '0');
        else
            fixed += digitsOnly.substr(0, static_cast<size_t>(exponent + 1)) + "." + digitsOnly.substr(static_cast<size_t>(exponent + 1));
    }
    else
        fixed += "0." + std::string(static_cast<size_t>(-exponent - 1), '0') + digitsOnly;

    return fixed.size() <= scientific.size() ? fixed : scientific;
}

} // namespace OverlayUi::Details
