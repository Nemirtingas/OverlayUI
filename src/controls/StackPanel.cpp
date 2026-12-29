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

enum class Orientation_e
{
    Vertical,
    Horizontal,
};

// Its children one after the other, in an ImGui group (LastRect is the group).
//  - Orientation: Vertical (default) or Horizontal (ImGui::SameLine between the children).
//  - Spacing:     pixels between two children; negative (default): ImGui's ItemSpacing. An invisible child takes no room.
//  - Children:    the child controls.
class StackPanel_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<StackPanel_t> &type)
    {
        type.Enum("Orientation", &StackPanel_t::_Orientation, {{"Vertical", Orientation_e::Vertical}, {"Horizontal", Orientation_e::Horizontal}});
        type.Property("Spacing", &StackPanel_t::_Spacing).Default(-1.0f).Describe("Pixels between two children; negative: the ImGui item spacing");
        type.Children("Children");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const bool horizontal = _Orientation == Orientation_e::Horizontal;

        ImGui::BeginGroup();
        bool drawnAny = false;
        for (const auto &child : Children())
        {
            // An invisible child takes no room: the spacing goes before the next visible one only. Moving the cursor for a child that draws nothing
            // would leave a SetCursorPos without an item: the spacing would add up, and ImGui asserts at EndGroup when it was the last child.
            if (!child->IsVisible(context.Binding()))
            {
                child->Draw(context); // Clears its LastRect.
                continue;
            }

            if (drawnAny)
            {
                if (horizontal)
                    ImGui::SameLine(0.0f, _Spacing);
                else if (_Spacing >= 0.0f)
                    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y + _Spacing);
            }

            drawnAny = child->Draw(context) || drawnAny;
        }
        ImGui::EndGroup();
    }

  private:
    Orientation_e _Orientation = Orientation_e::Vertical;
    float _Spacing             = -1.0f;
};

} // namespace

void RegisterStackPanel(ControlRegistry_t &registry)
{
    registry.Register<StackPanel_t>("StackPanel");
}

} // namespace OverlayUi::Details
