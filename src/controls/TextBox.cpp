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
#include "TextInput.h"

#include <OverlayUi/ViewLoader.h>

namespace OverlayUi::Details
{

namespace
{

// A single line text input (see TextInput.h for Text, ReadOnly, MaxLength, Enabled, Width and Tooltip).
//  - Hint:     bindable text shown, dimmed, while the box is empty.
//  - Password: literal bool: the characters are drawn as '*' and cannot be copied.
//  - SubmitCommand: bindable command of the ViewModel, run when the user presses Enter in the box, with the text as its parameter, if it can execute
//                   for that text (otherwise Enter does nothing and the text stays). The box keeps the focus. See TextInput.h.
//  - ClearOnSubmit: literal bool (default false): the box is emptied when the command is run (before it: the command reads its parameter).
class TextBox_t final : public TextInput_t
{
  public:
    static void Declare(ControlTypeBuilder_t<TextBox_t> &type)
    {
        DeclareText(type);
        type.Property("Hint", &TextBox_t::_Hint).Describe("Text shown while the box is empty");
        type.Property("Password", &TextBox_t::_Password).Describe("Draws the characters as '*'");
        type.Property("SubmitCommand", &TextBox_t::_SubmitCommand).Describe("Command run when Enter is pressed, with the text as parameter, if it can execute for that text");
        type.Property("ClearOnSubmit", &TextBox_t::_ClearOnSubmit).Describe("Empties the box when the command is run");
        DeclareCommon(type);
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const std::string hint = _Hint.Get(context.Binding());
        Submit_t submit;
        if (_HasSubmit)
        {
            submit.Command = &_SubmitCommand;
            submit.Clear   = _ClearOnSubmit;
        }
        DrawInput(context, false, _Password ? ImGuiInputTextFlags_Password : ImGuiInputTextFlags_None, hint.empty() ? nullptr : &hint, 0.0f, _HasSubmit ? &submit : nullptr);
    }

    void OnInitialized() override { _HasSubmit = Description()->IsGiven("SubmitCommand"); }

  private:
    Bound_t<std::string> _Hint;
    bool _Password = false;
    Bound_t<Value_t> _SubmitCommand;
    bool _ClearOnSubmit = false;
    bool _HasSubmit     = false;
};

} // namespace

void RegisterTextBox(ControlRegistry_t &registry)
{
    registry.Register<TextBox_t>("TextBox");
    registry.Register<TextBox_t>("SearchBox");
}

} // namespace OverlayUi::Details
