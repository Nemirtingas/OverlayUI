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

// The double <-> text conversions of src/CharConv.h, which replace the floating point std::from_chars / std::to_chars (missing from older
// libc++, macOS before 13.3): the syntax, the rounding and the output of those functions, whatever the locale of the application.

#include "ControlTestSupport.h"

#include "CharConv.h"

#include <clocale>
#include <cmath>
#include <cstdio>
#include <limits>
#include <locale>
#include <optional>
#include <string>

using namespace OverlayUi;
using namespace OverlayUi::Details;
using namespace OverlayUi::Tests;

namespace
{

bool Same(const std::string &actual, const char *expected)
{
    if (actual != expected)
        std::fprintf(stderr, "    got \"%s\", expected \"%s\"\n", actual.c_str(), expected);
    return actual == expected;
}

void ParseFollowsTheSyntaxOfFromChars()
{
    CHECK(ParseDecimal("0") == 0.0);
    CHECK(ParseDecimal("-12") == -12.0);
    CHECK(ParseDecimal("2.5") == 2.5);
    CHECK(ParseDecimal(".5") == 0.5);
    CHECK(ParseDecimal("5.") == 5.0);
    CHECK(ParseDecimal("1e3") == 1000.0);
    CHECK(ParseDecimal("1E-2") == 0.01);
    CHECK(ParseDecimal("2.5e+1") == 25.0);
    CHECK(ParseDecimal("0.1") == 0.1);
    CHECK(ParseDecimal("123456789012345678") == 123456789012345678.0);

    // Refused: what std::from_chars would not take as a whole, and what is not finite.
    for (const char *text : {"", " 1", "1 ", "+1", "-", ".", "e3", "1e", "1e+", "1.2.3", "0x10", "inf", "nan", "1,5", "1e999", "--1"})
    {
        if (ParseDecimal(text))
            std::fprintf(stderr, "    \"%s\" was accepted\n", text);
        CHECK(!ParseDecimal(text));
    }
}

void FixedHasExactlyTheDecimals()
{
    CHECK(Same(FormatFixed(0.5, 2), "0.50"));
    CHECK(Same(FormatFixed(2.0 / 3.0, 3), "0.667"));
    CHECK(Same(FormatFixed(-1.25, 1), "-1.2")); // Rounded to nearest even, as printf: 1.25 is exactly representable.
    CHECK(Same(FormatFixed(42.0, 0), "42"));
    CHECK(Same(FormatFixed(1234567.891, 2), "1234567.89"));
}

void GeneralIsPrintfG()
{
    CHECK(Same(FormatGeneral(0.1, 9), "0.1"));
    CHECK(Same(FormatGeneral(1.0 / 3.0, 9), "0.333333333"));
    CHECK(Same(FormatGeneral(123456789012.0, 9), "1.23456789e+11"));
    CHECK(Same(FormatGeneral(0.00001, 9), "1e-05"));
    CHECK(Same(FormatGeneral(-2.5, 9), "-2.5"));
}

void ShortestReadsBackExactly()
{
    // The outputs of std::to_chars(value) of MSVC, which has the floating point overloads: the fewest digits, then fixed or scientific
    // notation, whichever is shorter, fixed on a tie (10000 is 5 characters both ways).
    const struct
    {
        double Value;
        const char *Text;
    } reference[] = {
        {0.0, "0"},           {-0.0, "-0"},         {120.0, "120"},         {0.1, "0.1"},
        {0.5, "0.5"},         {-2.25, "-2.25"},     {1e8, "1e+08"},         {123456789.0, "123456789"},
        {0.0001, "1e-04"},    {0.001, "0.001"},     {1.25e-05, "1.25e-05"}, {0.1 + 0.2, "0.30000000000000004"},
        {1e16, "1e+16"},      {1e15, "1e+15"},      {100.0, "100"},         {1000.0, "1000"},
        {10000.0, "10000"},   {1e5, "1e+05"},       {1e6, "1e+06"},         {12345678.0, "12345678"},
        {0.00012, "0.00012"}, {4.9e-324, "5e-324"},
    };
    for (const auto &entry : reference)
        CHECK(Same(FormatShortest(entry.Value), entry.Text));

    for (double value : {0.1, 1.0 / 3.0, 2.0 / 3.0, 1e-300, 1.7976931348623157e308, 4.9e-324, 123.456, -98765.4321, 6.02214076e23})
    {
        const std::string text             = FormatShortest(value);
        const std::optional<double> parsed = ParseDecimal(text);
        if (!parsed || *parsed != value)
            std::fprintf(stderr, "    %s does not read back\n", text.c_str());
        CHECK(parsed && *parsed == value);
    }
}

// A host application may set a locale whose decimal separator is a comma: the conversions keep the point.
void TheLocaleOfTheApplicationIsIgnored()
{
    const std::locale previous = std::locale::global(std::locale::classic());
    const char *candidates[]   = {"fr_FR.UTF-8", "fr_FR", "French_France.1252", "de_DE.UTF-8", "German_Germany.1252"};
    bool changed               = false;
    for (const char *name : candidates)
    {
        try
        {
            std::locale::global(std::locale(name));
            std::setlocale(LC_ALL, name);
            changed = true;
            break;
        }
        catch (...)
        {
        }
    }
    CHECK(Same(FormatShortest(2.5), "2.5"));
    CHECK(Same(FormatFixed(2.5, 2), "2.50"));
    CHECK(Same(FormatGeneral(2.5, 9), "2.5"));
    CHECK(ParseDecimal("2.5") == 2.5);
    CHECK(!ParseDecimal("2,5"));
    std::locale::global(previous);
    std::setlocale(LC_ALL, "C");
    if (!changed)
        std::fprintf(stderr, "    (no comma locale installed: checked in the classic locale only)\n");
}

} // namespace

int main()
{
    const TestCase_t tests[] = {
        TEST_CASE(ParseFollowsTheSyntaxOfFromChars),
        TEST_CASE(FixedHasExactlyTheDecimals),
        TEST_CASE(GeneralIsPrintfG),
        TEST_CASE(ShortestReadsBackExactly),
        TEST_CASE(TheLocaleOfTheApplicationIsIgnored),
    };

    return RunTests("charconv_test", tests);
}
