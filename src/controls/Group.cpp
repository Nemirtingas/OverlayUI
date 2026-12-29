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

#include <algorithm>
#include <string>

namespace OverlayUi::Details
{

namespace
{

// A frame around its content, with a title on its top border (a "group box").
//  - Header:  bindable title; without one the frame has no gap.
//  - Width:   0 (default) fits the content; a positive number is a minimum width in pixels; a negative number fills the width left in the window,
//             minus that many pixels.
//  - Content: one child control (a StackPanel to put several).
// It is drawn as one ImGui group: LastRect includes the frame. The frame is made of lines on the window's draw list, not of a child window: the
// content does not scroll or clip by itself, and it costs no window.
class Group_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Group_t> &type)
    {
        type.Property("Header", &Group_t::_Header).Describe("Title on the top border");
        type.Property("Width", &Group_t::_Width).Describe("0: the content's width; positive: minimum width; negative: the available width minus this");
        type.Content("Content");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const ImGuiStyle &style  = ImGui::GetStyle();
        const std::string header = _Header.Get(context.Binding());
        const bool hasHeader     = !header.empty();
        const ImVec2 pad         = style.ItemSpacing;

        float minimumWidth = _Width;
        if (minimumWidth < 0.0f)
            minimumWidth = std::max(0.0f, ImGui::GetContentRegionAvail().x + minimumWidth);

        ImGui::BeginGroup();
        const ImVec2 origin = ImGui::GetCursorScreenPos();

        // The first line: the title, or only the minimum width (an empty item: its spacing is the top padding).
        float titleLeft = 0.0f, titleRight = 0.0f;
        if (hasHeader)
        {
            ImGui::SetCursorScreenPos(ImVec2(origin.x + pad.x * 2.0f, origin.y));
            ImGui::TextUnformatted(header.data(), header.data() + header.size());
            titleLeft  = ImGui::GetItemRectMin().x;
            titleRight = ImGui::GetItemRectMax().x;
            // The frame is at least as wide as its title, and a gap.
            minimumWidth = std::max(minimumWidth, titleRight - origin.x + pad.x);
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::Dummy(ImVec2(minimumWidth - (titleRight - origin.x), 0.0f));
        }
        else
        {
            ImGui::Dummy(ImVec2(minimumWidth, 0.0f));
        }

        // The content, inside the padding.
        ImGui::Indent(pad.x);
        ImGui::BeginGroup();
        for (const auto &child : Children())
            child->Draw(context);
        ImGui::EndGroup();
        ImGui::Unindent(pad.x);

        // The right and bottom padding, as items, so that the group (and the layout around it) includes them.
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::Dummy(ImVec2(pad.x, 0.0f));
        ImGui::Dummy(ImVec2(0.0f, pad.y * 0.5f));
        ImGui::EndGroup();

        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();

        // The frame: its top border runs through the middle of the title, leaving a gap around it.
        const float top       = origin.y + (hasHeader ? ImGui::GetTextLineHeight() * 0.5f : 0.0f);
        const float right     = max.x;
        const ImU32 color     = ImGui::GetColorU32(ImGuiCol_Border);
        const float thickness = std::max(1.0f, style.FrameBorderSize);
        ImDrawList *drawList  = ImGui::GetWindowDrawList();
        if (hasHeader)
        {
            drawList->PathLineTo(ImVec2(titleLeft - pad.x * 0.5f, top));
            drawList->PathLineTo(ImVec2(min.x, top));
            drawList->PathLineTo(ImVec2(min.x, max.y));
            drawList->PathLineTo(ImVec2(right, max.y));
            drawList->PathLineTo(ImVec2(right, top));
            drawList->PathLineTo(ImVec2(titleRight + pad.x * 0.5f, top));
            drawList->PathStroke(color, thickness);
        }
        else
        {
            drawList->AddRect(ImVec2(min.x, top), ImVec2(right, max.y), color, 0.0f, thickness);
        }

        SetLastRect(Rect_t{min, max});
    }

  private:
    Bound_t<std::string> _Header;
    float _Width = 0.0f;
};

} // namespace

void RegisterGroup(ControlRegistry_t &registry)
{
    registry.Register<Group_t>("Group");
}

} // namespace OverlayUi::Details
