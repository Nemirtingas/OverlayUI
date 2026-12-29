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

// A scrollable region around its content: an ImGui child window.
//  - Width, Height: bindable size in pixels, with ImGui's meaning: 0 (default) is the space left in the window, a negative number is the space left
//                   minus that many pixels.
//  - Border:        draws a border around the region.
//  - Horizontal:    allows a horizontal scrollbar (the vertical one is automatic).
//  - StickToBottom: keeps the view at the end of the content while it grows, as long as the user has not scrolled up (a log, a chat history); the
//                   view follows again when the user scrolls back to the bottom.
//  - Content:       one child control (a StackPanel to put several).
// LastRect is the region. The content scrolls and is clipped by the region, and the mouse wheel scrolls it when the pointer is over it.
class ScrollViewer_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<ScrollViewer_t> &type)
    {
        type.Property("Width", &ScrollViewer_t::_Width).Describe("Width in pixels; 0: the space left; negative: the space left minus this");
        type.Property("Height", &ScrollViewer_t::_Height).Describe("Height in pixels; 0: the space left; negative: the space left minus this");
        type.Property("Border", &ScrollViewer_t::_Border).Describe("Draws a border around the region");
        type.Property("Horizontal", &ScrollViewer_t::_Horizontal).Describe("Allows a horizontal scrollbar");
        type.Property("StickToBottom", &ScrollViewer_t::_StickToBottom).Describe("Follows the end of the content while it grows, unless the user scrolled up");
        type.Content("Content");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const ImVec2 size(_Width.Get(context.Binding()), _Height.Get(context.Binding()));
        const ImGuiChildFlags childFlags   = _Border ? ImGuiChildFlags_Borders : ImGuiChildFlags_None;
        const ImGuiWindowFlags windowFlags = _Horizontal ? ImGuiWindowFlags_HorizontalScrollbar : ImGuiWindowFlags_None;

        if (ImGui::BeginChild("##scroll", size, childFlags, windowFlags))
        {
            for (const auto &child : Children())
                child->Draw(context);

            // At the end of the content, in the frame that sees it grow: the scroll is applied by the next frame. ImGui's own scroll maximum is the one
            // of the previous frame, so "at the bottom" means "was at the bottom before the content grew".
            if (_StickToBottom && ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
                ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }

  private:
    Bound_t<float> _Width;
    Bound_t<float> _Height;
    bool _Border        = false;
    bool _Horizontal    = false;
    bool _StickToBottom = false;
};

} // namespace

void RegisterScrollViewer(ControlRegistry_t &registry)
{
    registry.Register<ScrollViewer_t>("ScrollViewer");
}

} // namespace OverlayUi::Details
