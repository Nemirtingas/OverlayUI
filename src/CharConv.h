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

#pragma once

#include <optional>
#include <string>
#include <string_view>

// Private header: conversions between doubles and text, without locale, with the semantics of the floating point std::from_chars and
// std::to_chars. Those overloads are not available everywhere (the libc++ of macOS only has them from macOS 13.3, and from_chars later still), so
// the library uses these on every platform: the same code runs, and is tested, wherever it is built.

namespace OverlayUi::Details
{

// The whole of `text` as a finite double, in the syntax of std::from_chars (chars_format::general): an optional '-', digits with an optional
// fraction (at least one digit in all), an optional exponent ('e' or 'E', optional sign, digits). No space, no '+', no hexadecimal, no "inf" or
// "nan". Empty when the text does not follow that syntax, or when the value is out of the range of a double.
std::optional<double> ParseDecimal(std::string_view text);

// Like std::to_chars(value, chars_format::fixed, decimals): exactly `decimals` digits after the point (none and no point for 0), rounded.
std::string FormatFixed(double value, int decimals);

// Like std::to_chars(value, chars_format::general, precision): printf's %.<precision>g.
std::string FormatGeneral(double value, int precision);

// Like std::to_chars(value): the fewest significant digits that read back as exactly `value`, in fixed or scientific notation, whichever is
// shorter (fixed on a tie): 120, 0.1, 1e+08, 1.25e-05, -0.
std::string FormatShortest(double value);

} // namespace OverlayUi::Details
