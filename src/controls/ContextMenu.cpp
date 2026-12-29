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
#include <OverlayUi/ViewLoader.h>
#include <OverlayUi/ViewModel.h>

#include <string>

namespace OverlayUi::Details
{

namespace
{

// A control and the context menu that a right click on it opens. The menu is attached by wrapping the control, not by a property of every control:
// a base property would have to be declared, drawn and saved by the core for all the controls, and the menu needs the area of what it is attached
// to, which only an enclosing control sees (the target is drawn as one ImGui group, so its whole area opens the menu, over its interactive children
// too).
//  - Content: the control the menu is attached to (slot 0, required).
//  - Menu:    the controls of the menu, usually MenuItems and Separators (slot 1). Drawn in a popup; a MenuItem closes it when clicked.
// A right click (released) over the area of Content opens the menu at the mouse; a right click over it while a menu is open moves the menu. The
// control takes the place of its Content in the layout (LastRect is the Content's area). Nothing is drawn when Content is invisible.
class ContextMenu_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<ContextMenu_t> &type)
    {
        type.Content("Content").Required();
        type.Children("Menu");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        ImGui::BeginGroup();
        bool drawn = false;
        for (const auto &child : Children())
        {
            if (child->Slot() == kContentSlot)
                drawn = child->Draw(context);
        }
        ImGui::EndGroup();

        const Rect_t area{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        SetLastRect(area);
        if (!drawn)
            return;

        // OpenPopup and BeginPopup run in the ID scope of this control: the same identifier, from the next ImGui call on.
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup) && ImGui::IsMouseHoveringRect(area.Min, area.Max))
        {
            ImGui::OpenPopup("##menu");
        }

        if (ImGui::BeginPopup("##menu"))
        {
            for (const auto &child : Children())
            {
                if (child->Slot() != kContentSlot)
                    child->Draw(context);
            }
            ImGui::EndPopup();
        }
    }

  private:
    static constexpr size_t kContentSlot = 0;
};

// An entry of a menu.
//  - Header:           bindable text.
//  - Command:          a command of the data context, run when the entry is clicked; the entry is disabled when the command cannot run.
//  - CommandParameter: bindable parameter given to the command.
//  - Enabled:          bindable; false disables the entry (default true).
//  - Checked:          bindable; when given, a check mark shows its value, and with a TwoWay binding the click toggles it.
//  - Shortcut:         text shown at the right of the entry (a reminder, it is not a key binding).
// An entry closes the popup that holds it when it is clicked. It can be used outside a popup (ImGui::MenuItem draws a selectable row anywhere).
class MenuItem_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<MenuItem_t> &type)
    {
        type.Property("Header", &MenuItem_t::_Header).Describe("Text of the entry");
        type.Property("Command", &MenuItem_t::_Command).Describe("Command run when the entry is clicked");
        type.Property("CommandParameter", &MenuItem_t::_CommandParameter).Describe("Parameter given to the command");
        type.Property("Enabled", &MenuItem_t::_Enabled).Default(true).Describe("false disables the entry");
        type.Property("Checked", &MenuItem_t::_Checked).Describe("Shows a check mark; TwoWay: the click toggles it");
        type.Property("Shortcut", &MenuItem_t::_Shortcut).Describe("Text shown at the right of the entry");
    }

  protected:
    void OnInitialized() override { _HasChecked = Description()->IsGiven("Checked"); }

    void OnDraw(const DrawContext_t &context) override
    {
        const BindingContext_t &binding = context.Binding();

        // Both values are borrowed for this frame only.
        const Value_t commandValue = _Command.Get(binding);
        const Value_t parameter    = _CommandParameter.Get(binding);
        const Command_t *command   = commandValue.AsCommand();

        const bool enabled = _Enabled.Get(binding) && (command == nullptr || command->CanExecute(parameter));
        const bool checked = _HasChecked && _Checked.Get(binding);

        _Label.clear();
        AppendDisplayText(_Label, _Header.Get(binding));
        _Label += "###item";

        if (ImGui::MenuItem(_Label.c_str(), _Shortcut.empty() ? nullptr : _Shortcut.c_str(), checked, enabled))
        {
            if (_HasChecked)
                _Checked.Set(binding, !checked);
            if (command != nullptr)
                context.Defer([command, parameter]() { command->Execute(parameter); }); // After the view was drawn.
        }
    }

  private:
    Bound_t<std::string> _Header;
    Bound_t<Value_t> _Command;
    Bound_t<Value_t> _CommandParameter;
    Bound_t<bool> _Enabled;
    Bound_t<bool> _Checked;
    std::string _Shortcut;

    bool _HasChecked = false;
    std::string _Label;
};

} // namespace

void RegisterContextMenu(ControlRegistry_t &registry)
{
    registry.Register<ContextMenu_t>("ContextMenu");
    registry.Register<MenuItem_t>("MenuItem");
}

} // namespace OverlayUi::Details
