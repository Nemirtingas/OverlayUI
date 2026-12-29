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

#include <string>

namespace OverlayUi::Details
{

namespace
{

// A text.
//  - Text: bindable string, drawn as is (no printf formatting: use the Format converter).
//  - Wrap: wraps at the right edge of the window.
class Text_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Text_t> &type)
    {
        type.Property("Text", &Text_t::_Text).Describe("The text");
        type.Property("Wrap", &Text_t::_Wrap).Describe("Wraps the text at the right edge of the window");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const std::string text = _Text.Get(context.Binding());
        if (_Wrap)
            ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
        if (_Wrap)
            ImGui::PopTextWrapPos();
    }

  private:
    Bound_t<std::string> _Text;
    bool _Wrap = false;
};

} // namespace

void RegisterText(ControlRegistry_t &registry)
{
    registry.Register<Text_t>("Text");
}

} // namespace OverlayUi::Details
