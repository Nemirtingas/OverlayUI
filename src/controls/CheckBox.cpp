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

#include <string>

namespace OverlayUi::Details
{

namespace
{

// A check box with its text.
//  - Text:      bindable label.
//  - IsChecked: bindable bool, TwoWay to write the user's choice to the ViewModel. With a literal the control keeps the choice itself (and it
//               survives the replacement of the view when the control is named).
//  - Enabled, Tooltip: see SimpleControl.h (a check box has no Width).
class CheckBox_t final : public SimpleControl_t
{
  public:
    static void Declare(ControlTypeBuilder_t<CheckBox_t> &type)
    {
        type.Property("Text", &CheckBox_t::_Text).Describe("The label, to the right of the box");
        type.Property("IsChecked", &CheckBox_t::_IsChecked).Describe("Bind it TwoWay to get the choice of the user");
        DeclareCommon(type, false);
    }

    void SaveState(ControlState_t &state) const override
    {
        SimpleControl_t::SaveState(state);
        if (_Edited)
            state.Set("IsChecked", Value_t(*_Edited));
    }

    void RestoreState(const ControlState_t &state) override
    {
        SimpleControl_t::RestoreState(state);
        const Value_t *checked = state.Find("IsChecked");
        if (checked != nullptr && checked->TryAsBool())
            _Edited = *checked->TryAsBool();
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const BindingContext_t &binding = context.Binding();
        const std::string text          = _Text.Get(binding);
        bool checked                    = ReadEditable(_IsChecked, _Edited, binding);

        BeginItem(context);
        if (ImGui::Checkbox(Label(text), &checked))
            WriteEditable(_IsChecked, _Edited, binding, checked);
        EndItem(context);
    }

  private:
    Bound_t<std::string> _Text;
    Bound_t<bool> _IsChecked;

    std::optional<bool> _Edited;
};

class RadioButton_t final : public SimpleControl_t
{
  public:
    static void Declare(ControlTypeBuilder_t<RadioButton_t> &type)
    {
        type.Property("Text", &RadioButton_t::_Text).Describe("The label, to the right of the box");
        type.Property("IsChecked", &RadioButton_t::_IsChecked).Describe("Bind it TwoWay to get the choice of the user");
        DeclareCommon(type, false);
    }

    void SaveState(ControlState_t &state) const override
    {
        SimpleControl_t::SaveState(state);
        if (_Edited)
            state.Set("IsChecked", Value_t(*_Edited));
    }

    void RestoreState(const ControlState_t &state) override
    {
        SimpleControl_t::RestoreState(state);
        const Value_t *checked = state.Find("IsChecked");
        if (checked != nullptr && checked->TryAsBool())
            _Edited = *checked->TryAsBool();
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const BindingContext_t &binding = context.Binding();
        const std::string text          = _Text.Get(binding);
        bool checked                    = ReadEditable(_IsChecked, _Edited, binding);

        BeginItem(context);
        if (ImGui::RadioButton(Label(text), checked))
            WriteEditable(_IsChecked, _Edited, binding, true);
        EndItem(context);
    }

  private:
    Bound_t<std::string> _Text;
    Bound_t<bool> _IsChecked;

    std::optional<bool> _Edited;
};

} // namespace

void RegisterCheckBox(ControlRegistry_t &registry)
{
    registry.Register<CheckBox_t>("CheckBox");
    registry.Register<RadioButton_t>("RadioButton");
}

} // namespace OverlayUi::Details
