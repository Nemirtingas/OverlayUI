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

#pragma once

// Private header: what the simple controls share.
//
// Common properties, declared by DeclareCommon:
//  - Enabled:  bindable bool (default true). A disabled control is dimmed and ignores the mouse and the keyboard (ImGui::BeginDisabled).
//  - Width:    bindable number of pixels. 0 (default): the width ImGui gives the item. Negative: that many pixels short of the right edge of the
//              window content (-1 fills it), as ImGui::SetNextItemWidth. Not declared by the controls that have no width of their own (CheckBox).
//  - Tooltip:  bindable text shown when the mouse rests on the control (also when it is disabled).
// plus Visible (the base property).
//
// The label of an ImGui widget is its text followed by "###c": the ImGui identifier does not depend on the text (a text that changes does not
// lose the focus of a widget), and the identifier is made unique by the PushID of Control_t::Draw. The text goes through AppendDisplayText
// (DisplayText.h): a text that contains "##" (a name typed by a user) is shown whole instead of being cut there by ImGui.

#include <OverlayUi/ControlRegistry.h>

#include <optional>
#include <string>

namespace OverlayUi::Details
{

class SimpleControl_t : public Control_t
{
  protected:
    // Declares Enabled, Tooltip and, unless `width` is false, Width. Call it last in Declare: the properties of the control come first.
    template <typename C>
    static void DeclareCommon(ControlTypeBuilder_t<C> &type, bool width = true)
    {
        Bound_t<bool> C::*enabled        = &SimpleControl_t::_Enabled;
        Bound_t<std::string> C::*tooltip = &SimpleControl_t::_Tooltip;
        type.Property("Enabled", enabled).Default(true).Describe("False: the control is dimmed and does not react to the user");
        if (width)
        {
            Bound_t<float> C::*widthMember = &SimpleControl_t::_Width;
            type.Property("Width", widthMember).Describe("Pixels. 0: the default width. Negative: pixels short of the right edge (-1 fills the window)");
        }
        type.Property("Tooltip", tooltip).Describe("Text shown when the mouse rests on the control");
    }

    // The value of Width (0 when the control has none).
    float WidthOf(const DrawContext_t &context) const;

    // Start and end of the ImGui item(s) of the control. BeginItem opens a disabled scope when Enabled is false or `forceDisabled` is true;
    // EndItem takes LastRect from the last item (call it once every popup of the control is closed), closes the scope and shows the tooltip.
    void BeginItem(const DrawContext_t &context, bool forceDisabled = false);
    void EndItem(const DrawContext_t &context);

    // "<text>###c", valid until the next call. HiddenLabel(): "##c", for a widget whose text is drawn by something else.
    const char *Label(const std::string &text);
    const char *HiddenLabel();

    // A value that the user edits (a check box, a slider...) and whose property is a literal: the control keeps the edit itself (the literal is
    // the initial value), and SaveState / RestoreState carry it to the replacement of the view. With a binding, the value lives in the ViewModel.
    template <typename T>
    static T ReadEditable(const Bound_t<T> &bound, const std::optional<T> &edited, const BindingContext_t &context)
    {
        if (!bound.IsBound() && edited)
            return *edited;
        return bound.Get(context);
    }

    // Writes the value the user chose: to the ViewModel for a binding (a OneWay one refuses it, the source decides), otherwise in `edited`.
    template <typename T>
    static void WriteEditable(const Bound_t<T> &bound, std::optional<T> &edited, const BindingContext_t &context, const T &value)
    {
        if (bound.IsBound())
            bound.Set(context, value);
        else
            edited = value;
    }

  private:
    Bound_t<bool> _Enabled = true;
    Bound_t<float> _Width;
    Bound_t<std::string> _Tooltip;

    bool _Disabled = false;
    std::string _Label;
};

} // namespace OverlayUi::Details
