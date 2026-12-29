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

namespace OverlayUi::Details
{
namespace
{
class Card_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Card_t> &type)
    {
        type.Property("Header", &Card_t::_Header);
        type.Property("Width", &Card_t::_Width).Default(-1.0);
        type.Property("Height", &Card_t::_Height);
        type.Content("Content");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        float width  = _Width.Get(context.Binding());
        float height = _Height.Get(context.Binding());
        if (width < 0)
            width = std::max(1.0f, ImGui::GetContentRegionAvail().x + width);
        ImGuiChildFlags flags = ImGuiChildFlags_AlwaysUseWindowPadding;
        if (height == 0)
            flags |= ImGuiChildFlags_AutoResizeY;
        if (ImGui::BeginChild("##card", ImVec2(width, height), flags))
        {
            auto header = _Header.Get(context.Binding());
            if (!header.empty())
            {
                ImGui::TextUnformatted(header.data(), header.data() + header.size());
                ImGui::Spacing();
            }
            for (const auto &child : Children())
                child->Draw(context);
        }
        ImGui::EndChild();
    }

  private:
    Bound_t<std::string> _Header;
    Bound_t<float> _Width, _Height;
};
} // namespace
void RegisterCard(ControlRegistry_t &registry)
{
    registry.Register<Card_t>("Card");
}
} // namespace OverlayUi::Details
