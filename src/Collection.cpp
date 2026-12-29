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

#include <OverlayUi/Collection.h>

namespace OverlayUi
{

bool ListKeyLess_t::operator()(const Value_t &left, const Value_t &right) const
{
    // Rank: Int, then String, then everything else (not a key).
    const auto rank = [](const Value_t &value) { return value.Type() == ValueType_e::Int ? 0 : (value.Type() == ValueType_e::String ? 1 : 2); };

    const int leftRank  = rank(left);
    const int rightRank = rank(right);
    if (leftRank != rightRank)
        return leftRank < rightRank;

    switch (leftRank)
    {
        case 0: return left.AsInt() < right.AsInt();
        case 1: return left.AsStringView() < right.AsStringView();
        default: return false;
    }
}

} // namespace OverlayUi
