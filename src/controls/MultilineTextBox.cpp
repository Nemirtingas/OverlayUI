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

namespace OverlayUi::Details
{

namespace
{

// A multi line text input, scrolling when the text does not fit (see TextInput.h for Text, ReadOnly, MaxLength, Enabled, Width and Tooltip).
//  - Height:   bindable pixels. 0 (default): eight lines. Negative: pixels short of the bottom of the window content.
//  - WordWrap: literal bool (default true): long lines wrap at the right edge instead of scrolling sideways.
class MultilineTextBox_t final : public TextInput_t
{
  public:
    static void Declare(ControlTypeBuilder_t<MultilineTextBox_t> &type)
    {
        DeclareText(type);
        type.Property("Height", &MultilineTextBox_t::_Height).Describe("Pixels. 0: eight lines. Negative: pixels short of the bottom of the window");
        type.Property("WordWrap", &MultilineTextBox_t::_WordWrap).Default(true).Describe("Long lines wrap at the right edge");
        DeclareCommon(type);
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        DrawInput(context, true, _WordWrap ? ImGuiInputTextFlags_WordWrap : ImGuiInputTextFlags_None, nullptr, _Height.Get(context.Binding()));
    }

  private:
    Bound_t<float> _Height;
    bool _WordWrap = true;
};

} // namespace

void RegisterMultilineTextBox(ControlRegistry_t &registry)
{
    registry.Register<MultilineTextBox_t>("MultilineTextBox");
}

} // namespace OverlayUi::Details
