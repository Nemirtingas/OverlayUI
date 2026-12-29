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

// Private header: what TextBox and MultilineTextBox share (an ImGui text input over a buffer that the control owns).
//
//  - Text:      bindable string. The input edits a buffer of the control, never the ViewModel's string: while the user is typing in it (the widget
//               is active) the buffer is the truth and what the ViewModel holds is not read; otherwise the buffer is the bound value again on every
//               frame. Every edit is written with Set (bind it TwoWay); a OneWay binding refuses it and the text goes back to the bound value when
//               the user leaves the box. With a literal Text the control keeps the typed text (and SaveState carries it, for a named control).
//  - ReadOnly:  bindable bool: the text can be selected and copied, not edited.
//  - MaxLength: literal number of bytes at most (0, default: no limit). The text is cut on a character boundary.
//  - Enabled, Width, Tooltip: see SimpleControl.h.
//
// A single line input can also submit its text (TextBox: SubmitCommand, ClearOnSubmit): when the user presses Enter in it, the command of the
// ViewModel runs, after the view was drawn, with the text as its parameter, if the command can execute for that text (Command_t::CanExecute: otherwise
// Enter does nothing). With ClearOnSubmit the box is emptied first (the ViewModel's text is written "" with a TwoWay binding), so the command must
// read its parameter, not the property. The box keeps the keyboard focus after Enter (ImGui would release it), so that the user types the next line.

#include "SimpleControl.h"
#include <OverlayUi/TextInput.h>

#include <optional>
#include <string>

namespace OverlayUi::Details
{

class TextInput_t : public SimpleControl_t, public OverlayUi::TextInput_t
{
  public:
    void Clear() override;
    void SaveState(ControlState_t &state) const override;
    void RestoreState(const ControlState_t &state) override;

  protected:
    // Declares Text, ReadOnly and MaxLength.
    template <typename C>
    static void DeclareText(ControlTypeBuilder_t<C> &type)
    {
        Bound_t<std::string> C::*text = &TextInput_t::_Text;
        Bound_t<bool> C::*readOnly    = &TextInput_t::_ReadOnly;
        int C::*maxLength             = &TextInput_t::_MaxLength;
        type.Property("Text", text).Describe("The text. Bind it TwoWay to get what the user types");
        type.Property("ReadOnly", readOnly).Describe("The text can be selected and copied but not edited");
        type.Property("MaxLength", maxLength).Describe("Most bytes the user can type; 0: no limit");
    }

    // What a single line input does when Enter is pressed in it: `Command` is the bound command (null: nothing, and ImGui's own behavior), `Clear`
    // empties the box when the command is run.
    struct Submit_t
    {
        const Bound_t<Value_t> *Command = nullptr;
        bool Clear                      = false;
    };

    // Draws the input. `height`: of a multiline input (0: eight lines), ignored by a single line one. `extraFlags`: ImGuiInputTextFlags_*.
    // `hint`: the text shown while the box is empty, single line only, null for none. `submit`: single line only, null for none.
    void DrawInput(const DrawContext_t &context, bool multiline, ImGuiInputTextFlags extraFlags, const std::string *hint, float height, const Submit_t *submit = nullptr);

  private:
    void _Submit(const DrawContext_t &context, const Submit_t &submit);

    Bound_t<std::string> _Text;
    Bound_t<bool> _ReadOnly;
    int _MaxLength     = 0;
    bool _ClearPending = false;

    std::string _Buffer;
    std::optional<std::string> _Edited; // The text the user typed when Text is a literal.
    bool _ReportedWrongType = false;    // The SubmitCommand is not a command: reported once.
};

} // namespace OverlayUi::Details
