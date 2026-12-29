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

#include <OverlayUi/CustomRenderer.h>

#include <OverlayUi/Log.h>
#include <OverlayUi/UiQueue.h>

#include "Names.h"

#include <algorithm>

namespace OverlayUi
{

CustomRendererRegistry_t::CustomRendererRegistry_t() = default;

CustomRendererRegistry_t::~CustomRendererRegistry_t() = default;

bool CustomRendererRegistry_t::Register(std::string_view name, CustomDraw_t draw)
{
    AssertInAnyUiQueue();

    if (!Details::IsValidName(name))
    {
        OVERLAYUI_ERROR("CustomRendererRegistry: renderer not registered: \"%.*s\" is not a valid name", static_cast<int>(name.size()), name.data());
        return false;
    }

    if (!draw)
    {
        OVERLAYUI_ERROR("CustomRendererRegistry: renderer \"%.*s\" not registered: no draw function", static_cast<int>(name.size()), name.data());
        return false;
    }

    if (Find(name) != nullptr)
    {
        OVERLAYUI_ERROR("CustomRendererRegistry: renderer \"%.*s\" is already registered", static_cast<int>(name.size()), name.data());
        return false;
    }

    _Renderers.push_back(std::make_shared<const CustomRenderer_t>(std::string(name), std::move(draw)));
    return true;
}

bool CustomRendererRegistry_t::Unregister(std::string_view name)
{
    AssertInAnyUiQueue();

    const auto it = std::find_if(_Renderers.begin(), _Renderers.end(), [name](const auto &renderer) { return renderer->Name() == name; });
    if (it == _Renderers.end())
        return false;
    _Renderers.erase(it);
    return true;
}

std::shared_ptr<const CustomRenderer_t> CustomRendererRegistry_t::Find(std::string_view name) const
{
    AssertInAnyUiQueue();

    for (const auto &renderer : _Renderers)
    {
        if (renderer->Name() == name)
            return renderer;
    }
    return nullptr;
}

std::vector<std::string> CustomRendererRegistry_t::Names() const
{
    AssertInAnyUiQueue();

    std::vector<std::string> names;
    names.reserve(_Renderers.size());
    for (const auto &renderer : _Renderers)
        names.push_back(renderer->Name());
    return names;
}

} // namespace OverlayUi
