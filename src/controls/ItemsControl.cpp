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
#include "ItemsHost.h"

namespace OverlayUi::Details
{

namespace
{

enum class Orientation_e
{
    Vertical,
    Horizontal,
};

// The elements of a list, each drawn with the template (see ItemsHost_t for the instances, the keys, the clipping and the state).
//  - Items:         bindable list (`{Binding Players}`). Required.
//  - ItemTemplate:  the control instantiated for each element, whose data context is the element: `{"Type": "Text", "Text": "{Binding Title}"}`;
//                   `Source=Parent` reaches the data context of the ItemsControl, `Source=Root` the one of the view. Required.
//  - Orientation:   Vertical (default: one element below the other) or Horizontal (one line; never clipped).
//  - ItemHeight, ClipThreshold: a fixed height per element, and the number of elements above which only the visible ones are drawn.
// LastRect is the group of the elements.
class ItemsControl_t final : public ItemsHost_t
{
  public:
    static void Declare(ControlTypeBuilder_t<ItemsControl_t> &type)
    {
        DeclareItems(type);
        type.Enum("Orientation", &ItemsControl_t::_Orientation, {{"Vertical", Orientation_e::Vertical}, {"Horizontal", Orientation_e::Horizontal}});
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        ImGui::BeginGroup();
        DrawElements(context, _Orientation == Orientation_e::Horizontal);
        ImGui::EndGroup();
    }

    void OnDrawElement(const Element_t &element) override { element.Instance.Control->Draw(element.Context); }

  private:
    Orientation_e _Orientation = Orientation_e::Vertical;
};

} // namespace

void RegisterItemsControl(ControlRegistry_t &registry)
{
    registry.Register<ItemsControl_t>("ItemsControl");
}

} // namespace OverlayUi::Details
