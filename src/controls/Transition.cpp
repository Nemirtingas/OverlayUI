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
#include <cmath>

namespace OverlayUi::Details
{
namespace
{
// ImGui's frame clock is advanced by the host and by the deterministic harness.
// No worker, timer or allocation is needed for the transition's own state.
class Transition_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Transition_t> &type)
    {
        type.Property("Duration", &Transition_t::_Duration).Default(0.18);
        type.Property("OffsetY", &Transition_t::_OffsetY);
        type.Content("Content");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const int frame = ImGui::GetFrameCount();
        if (frame != _LastFrame + 1)
            _Started = ImGui::GetTime();
        _LastFrame           = frame;
        const float duration = _Duration.Get(context.Binding());
        float progress       = duration > 0 && std::isfinite(duration) ? std::clamp(float((ImGui::GetTime() - _Started) / duration), 0.0f, 1.0f) : 1.0f;
        progress             = progress * progress * (3.0f - 2.0f * progress);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * progress);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + _OffsetY.Get(context.Binding()) * (1 - progress));
        ImGui::BeginGroup();
        for (const auto &child : Children())
            child->Draw(context);
        ImGui::EndGroup();
        ImGui::PopStyleVar();
    }

  private:
    Bound_t<float> _Duration, _OffsetY;
    int _LastFrame  = -2;
    double _Started = 0;
};
} // namespace
void RegisterTransition(ControlRegistry_t &registry)
{
    registry.Register<Transition_t>("Transition");
}
} // namespace OverlayUi::Details
