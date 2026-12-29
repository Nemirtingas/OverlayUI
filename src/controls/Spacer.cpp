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

namespace OverlayUi::Details
{

namespace
{

// An empty space, in a StackPanel for instance.
//  - Width, Height: bindable pixels (defaults 0 and 8). In a horizontal StackPanel set the width, in a vertical one the height.
class Spacer_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Spacer_t> &type)
    {
        type.Property("Width", &Spacer_t::_Width).Describe("Pixels");
        type.Property("Height", &Spacer_t::_Height).Default(8.0f).Describe("Pixels");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override { ImGui::Dummy(ImVec2(_Width.Get(context.Binding()), _Height.Get(context.Binding()))); }

  private:
    Bound_t<float> _Width;
    Bound_t<float> _Height = 8.0f;
};

} // namespace

void RegisterSpacer(ControlRegistry_t &registry)
{
    registry.Register<Spacer_t>("Spacer");
}

} // namespace OverlayUi::Details
