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

#include <string_view>

// Private header: the lexical rules of the names of the members of a ViewModel, shared by the declaration of the members (ViewModel.cpp) and by the
// parser of binding paths (Path.cpp), so that a name accepted by one is always accepted by the other.

namespace OverlayUi::Details
{

// ASCII letters, '_', and the bytes of a UTF-8 sequence (>= 0x80): these can start a name.
inline bool IsNameStart(char character)
{
    const unsigned char c = static_cast<unsigned char>(character);
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80;
}

// A name start or an ASCII digit.
inline bool IsNameChar(char character)
{
    return IsNameStart(character) || (character >= '0' && character <= '9');
}

// Letters, digits and '_', not starting with a digit; the bytes of a UTF-8 sequence are letters.
inline bool IsValidName(std::string_view name)
{
    if (name.empty() || !IsNameStart(name.front()))
        return false;

    for (const char c : name)
    {
        if (!IsNameChar(c))
            return false;
    }
    return true;
}

} // namespace OverlayUi::Details
