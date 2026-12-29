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

#include <OverlayUi/ControlRegistry.h>

#include <string>

namespace OverlayUi::Details
{

namespace
{

// A horizontal line across the window content, with a text in it when Text is not empty.
//  - Text: bindable text drawn on the line.
class Separator_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Separator_t> &type) { type.Property("Text", &Separator_t::_Text).Describe("Text drawn in the line; empty: a plain line"); }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const std::string text = _Text.Get(context.Binding());
        if (text.empty())
        {
            ImGui::Separator();
        }
        else
        {
            ImGui::SeparatorText(DisplayText(text).c_str());
        }
    }

  private:
    Bound_t<std::string> _Text;
};

} // namespace

void RegisterSeparator(ControlRegistry_t &registry)
{
    registry.Register<Separator_t>("Separator");
}

} // namespace OverlayUi::Details
