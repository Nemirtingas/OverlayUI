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
#include "DisplayText.h"
#include "SimpleControl.h"

#include <OverlayUi/ViewLoader.h>

#include <algorithm>
#include <cfloat>
#include <string>

namespace OverlayUi::Details
{

namespace
{

// A bar that fills from the left as Value goes from Minimum to Maximum.
//  - Value:           bindable number.
//  - Minimum, Maximum: bindable numbers (defaults 0 and 1). A value outside is clamped; an empty range draws an empty bar.
//  - IsIndeterminate: bindable bool: the bar shows a moving block instead of Value (a task whose progress is not known).
//  - Text:            bindable text drawn over the bar. Absent: the percentage ("40%"). Given and empty: nothing.
//  - Height:          bindable pixels (0, default: the height of a line of text).
//  - Enabled, Width, Tooltip: see SimpleControl.h. Width 0 (default): fills the window.
class ProgressBar_t final : public SimpleControl_t
{
  public:
    static void Declare(ControlTypeBuilder_t<ProgressBar_t> &type)
    {
        type.Property("Value", &ProgressBar_t::_Value).Describe("Current value, between Minimum and Maximum");
        type.Property("Minimum", &ProgressBar_t::_Minimum).Default(0.0).Describe("Value of an empty bar");
        type.Property("Maximum", &ProgressBar_t::_Maximum).Default(1.0).Describe("Value of a full bar");
        type.Property("IsIndeterminate", &ProgressBar_t::_IsIndeterminate).Describe("Shows a moving block: the progress is not known");
        type.Property("Text", &ProgressBar_t::_Text).Describe("Text over the bar; absent: the percentage, empty: none");
        type.Property("Height", &ProgressBar_t::_Height).Describe("Pixels; 0: one line of text");
        DeclareCommon(type);
    }

  protected:
    void OnInitialized() override { _HasText = Description()->IsGiven("Text"); }

    void OnDraw(const DrawContext_t &context) override
    {
        const BindingContext_t &binding = context.Binding();
        const double minimum            = _Minimum.Get(binding);
        const double maximum            = _Maximum.Get(binding);
        const double value              = _Value.Get(binding);

        float fraction = 0.0f;
        if (_IsIndeterminate.Get(binding))
            fraction = static_cast<float>(-1.0 * ImGui::GetTime()); // ImGui: a negative fraction is the moving block.
        else if (maximum > minimum)
            fraction = static_cast<float>(std::clamp((value - minimum) / (maximum - minimum), 0.0, 1.0));

        const std::string text = _HasText ? DisplayText(_Text.Get(binding)) : std::string();
        const float width      = WidthOf(context);

        BeginItem(context);
        ImGui::ProgressBar(fraction, ImVec2(width != 0.0f ? width : -FLT_MIN, _Height.Get(binding)), _HasText ? text.c_str() : nullptr);
        EndItem(context);
    }

  private:
    Bound_t<double> _Value;
    Bound_t<double> _Minimum = 0.0;
    Bound_t<double> _Maximum = 1.0;
    Bound_t<bool> _IsIndeterminate;
    Bound_t<std::string> _Text;
    Bound_t<float> _Height;

    bool _HasText = false;
};

} // namespace

void RegisterProgressBar(ControlRegistry_t &registry)
{
    registry.Register<ProgressBar_t>("ProgressBar");
}

} // namespace OverlayUi::Details
