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

#include "SimpleControl.h"

#include "DisplayText.h"

#include <OverlayUi/Style.h>

namespace OverlayUi::Details
{

float SimpleControl_t::WidthOf(const DrawContext_t &context) const
{
    return _Width.Get(context.Binding());
}

void SimpleControl_t::BeginItem(const DrawContext_t &context, bool forceDisabled)
{
    _Disabled = forceDisabled || !_Enabled.Get(context.Binding());
    ImGui::BeginDisabled(_Disabled);
}

void SimpleControl_t::EndItem(const DrawContext_t &context)
{
    // The last item is the control's: a combo box has closed its popup, which gives the item back.
    SetLastRect(Rect_t{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()});

    // The tooltip is not part of the disabled scope: it would be dimmed.
    ImGui::EndDisabled();

    // ForTooltip: the mouse must rest on the item for a moment, and it counts when the item is disabled.
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
    {
        const std::string tooltip = _Tooltip.Get(context.Binding());
        // The tooltip is another surface than the control: the colors of the control's container, not those of its own style.
        ParentColorsScope_t parentColors(OwnStyle());
        if (!tooltip.empty() && ImGui::BeginTooltip())
        {
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
            ImGui::TextUnformatted(tooltip.data(), tooltip.data() + tooltip.size());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
}

const char *SimpleControl_t::Label(const std::string &text)
{
    _Label.clear();
    AppendDisplayText(_Label, text); // A "##" in the text is shown, not read as the end of the label.
    _Label.append("###c");
    return _Label.c_str();
}

const char *SimpleControl_t::HiddenLabel()
{
    return "##c";
}

} // namespace OverlayUi::Details
