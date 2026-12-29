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

#include "BuiltIns.h"

#include <OverlayUi/ControlRegistry.h>
#include <OverlayUi/CustomRenderer.h>

#include <exception>
#include <stdexcept>
#include <string>

namespace OverlayUi::Details
{

namespace
{

// The way out for what the view language does not cover (CustomRenderer.h).
//  - Renderer: the name of a draw function registered by the host (LoadOptions_t::CustomRenderers), looked up when the view is loaded.
//  - every other member: a free property (literal or binding), read by the draw function through its CustomDrawContext_t.
class Custom_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Custom_t> &type)
    {
        type.Reference<CustomRenderer_t>("Renderer", &Custom_t::_Renderer, &Custom_t::_Resolve).Required().Describe("Name of the draw function registered by the host");
        type.FreeProperties(&Custom_t::_Properties, "Read by the draw function: literals (booleans, numbers, strings) or bindings");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        if (_Renderer == nullptr)
            return;

        // One group: LastRect is everything the function drew. An exception leaves it open; Control_t::Draw restores the stacks (the group included).
        ImGui::BeginGroup();
        try
        {
            const CustomDrawContext_t drawContext(*this, context, _Properties, _Renderer->Name());
            _Renderer->Draw()(drawContext);
        }
        catch (const std::exception &e)
        {
            throw std::runtime_error("renderer \"" + _Renderer->Name() + "\": " + e.what());
        }
        catch (...)
        {
            throw std::runtime_error("renderer \"" + _Renderer->Name() + "\": unknown exception");
        }
        ImGui::EndGroup();
    }

  private:
    static std::shared_ptr<const CustomRenderer_t> _Resolve(const std::string &name, const LoadContext_t &context)
    {
        const CustomRendererRegistry_t *renderers        = context.CustomRenderers();
        std::shared_ptr<const CustomRenderer_t> renderer = renderers == nullptr ? nullptr : renderers->Find(name);
        if (renderer == nullptr)
            context.Fail(LoadErrorKind_e::InvalidValue, "unknown renderer \"" + name + "\"" + (renderers == nullptr ? " (the host registered none)" : ""));
        return renderer;
    }

    std::shared_ptr<const CustomRenderer_t> _Renderer;
    FreeProperties_t _Properties;
};

} // namespace

void RegisterCustom(ControlRegistry_t &registry)
{
    registry.Register<Custom_t>("Custom");
}

} // namespace OverlayUi::Details
