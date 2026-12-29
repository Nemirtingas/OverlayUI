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
#include "SimpleControl.h"
#include <algorithm>

namespace OverlayUi::Details
{
namespace
{
class Avatar_t final : public SimpleControl_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Avatar_t> &type)
    {
        type.Property("Source", &Avatar_t::_Source);
        type.Property("Text", &Avatar_t::_Text).Describe("Name used for the initial when no image is available");
        type.Property("Size", &Avatar_t::_Size).Default(48.0);
        type.Property("Online", &Avatar_t::_Online);
        DeclareCommon(type, false);
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const float size  = std::clamp(_Size.Get(context.Binding()), 8.0f, 512.0f);
        const auto origin = ImGui::GetCursorScreenPos();
        const ImVec2 end(origin.x + size, origin.y + size);
        BeginItem(context);
        ImGui::Dummy(ImVec2(size, size));
        auto *draw       = ImGui::GetWindowDrawList();
        const auto image = _Source.Get(context.Binding());
        if (image.IsValid())
            draw->AddImageRounded(ImTextureRef(image.Texture), origin, end, ImVec2(0, 0), ImVec2(1, 1), ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), size * 0.5f);
        else
        {
            draw->AddCircleFilled(ImVec2(origin.x + size * 0.5f, origin.y + size * 0.5f), size * 0.5f, ImGui::GetColorU32(ImGuiCol_Header));
            auto text = _Text.Get(context.Binding());
            if (text.empty())
                text = "?";
            size_t length = 1;
            while (length < text.size() && (static_cast<unsigned char>(text[length]) & 0xc0) == 0x80)
                ++length;
            text.resize(length);
            const auto measured = ImGui::CalcTextSize(text.c_str());
            draw->AddText(ImVec2(origin.x + (size - measured.x) * 0.5f, origin.y + (size - measured.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), text.c_str());
        }
        if (_Online.Get(context.Binding()))
        {
            const ImVec2 center(end.x - size * 0.12f, end.y - size * 0.12f);
            draw->AddCircleFilled(center, size * 0.13f, ImGui::GetColorU32(ImGuiCol_WindowBg));
            draw->AddCircleFilled(center, size * 0.09f, ImGui::GetColorU32(ImGuiCol_CheckMark));
        }
        EndItem(context);
    }

  private:
    Bound_t<ImageRef_t> _Source;
    Bound_t<std::string> _Text;
    Bound_t<float> _Size;
    Bound_t<bool> _Online;
};
} // namespace
void RegisterAvatar(ControlRegistry_t &registry)
{
    registry.Register<Avatar_t>("Avatar");
}
} // namespace OverlayUi::Details
