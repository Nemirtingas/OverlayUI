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

#include <OverlayUi/EmbeddedViews.h>

namespace OverlayUi
{

namespace
{

EmbeddedView_t ToView(const EmbeddedViewData_t &row)
{
    EmbeddedView_t view;
    view.Name    = row.Name != nullptr ? std::string_view(row.Name) : std::string_view();
    view.Content = row.Data != nullptr ? std::string_view(reinterpret_cast<const char *>(row.Data), row.Size) : std::string_view();
    return view;
}

} // namespace

EmbeddedViews_t::EmbeddedViews_t(const EmbeddedViewData_t *table, size_t count) noexcept
    : _Table(count == 0 ? nullptr : table)
    , _Count(table == nullptr ? 0 : count)
{
}

std::vector<EmbeddedView_t> EmbeddedViews_t::Views() const
{
    std::vector<EmbeddedView_t> views;
    views.reserve(_Count);
    for (size_t i = 0; i < _Count; ++i)
        views.push_back(ToView(_Table[i]));
    return views;
}

std::vector<std::string_view> EmbeddedViews_t::Names() const
{
    std::vector<std::string_view> names;
    names.reserve(_Count);
    for (size_t i = 0; i < _Count; ++i)
        names.push_back(ToView(_Table[i]).Name);
    return names;
}

bool EmbeddedViews_t::Has(std::string_view name) const noexcept
{
    return Find(name).has_value();
}

std::optional<std::string_view> EmbeddedViews_t::Find(std::string_view name) const noexcept
{
    if (name.empty())
        return std::nullopt;

    for (size_t i = 0; i < _Count; ++i)
    {
        const EmbeddedView_t view = ToView(_Table[i]);
        if (view.Name == name)
            return view.Content;
    }
    return std::nullopt;
}

} // namespace OverlayUi
