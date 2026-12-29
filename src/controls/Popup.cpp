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

// A popup window, opened by a property.
//  - IsOpen:   bindable, TwoWay to follow the user. true opens the popup; false closes it. When ImGui closes it (a click outside, Escape, another popup
//              opening, the close button of a modal), false is written.
//  - Modal:    a modal popup: it blocks the rest of the UI, is centered on the display and has a title bar.
//  - Title:    title of a modal popup (bindable; its identity does not depend on it). A popup that is not modal has no title bar.
//  - Closable: shows the close button of a modal popup (default true).
//  - Flags:    ImGui window flags by name.
//  - Content:  one child control (a StackPanel to put several).
// A popup that is not modal opens at the mouse position, as ImGui's do. The popup is not part of the layout, but the control is an item of its
// parent, so a StackPanel spaces it like a child: put it where the spacing does not matter (at the end). LastRect is the popup window while it is
// open, empty otherwise. It is drawn, with its content, only in the frames where its parent is: place it where its data context is the one it needs.
class Popup_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Popup_t> &type)
    {
        type.Property("IsOpen", &Popup_t::_IsOpen).Describe("true opens the popup, false closes it; TwoWay to follow the user closing it");
        type.Property("Modal", &Popup_t::_Modal).Describe("A modal popup blocks the UI behind it and is centered");
        type.Property("Title", &Popup_t::_Title).Describe("Title of a modal popup");
        type.Property("Closable", &Popup_t::_Closable).Default(true).Describe("Shows the close button of a modal popup");
        type.Flags(
                "Flags",
                &Popup_t::_Flags,
                {
                    {"NoTitleBar", ImGuiWindowFlags_NoTitleBar},
                    {"NoResize", ImGuiWindowFlags_NoResize},
                    {"NoMove", ImGuiWindowFlags_NoMove},
                    {"NoScrollbar", ImGuiWindowFlags_NoScrollbar},
                    {"NoCollapse", ImGuiWindowFlags_NoCollapse},
                    {"AlwaysAutoResize", ImGuiWindowFlags_AlwaysAutoResize},
                    {"NoBackground", ImGuiWindowFlags_NoBackground},
                    {"NoSavedSettings", ImGuiWindowFlags_NoSavedSettings},
                })
            .Describe("ImGui window flags");
        type.Content("Content");
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const bool wanted = _IsOpen.Get(context.Binding());

        // The same label for opening and drawing: a modal's title is part of it, behind "###" so that a new title keeps the identity.
        _Label.clear();
        if (_Modal)
            AppendDisplayText(_Label, _Title.Get(context.Binding()));
        _Label += "###popup";

        if (wanted && !_Opened)
        {
            ImGui::OpenPopup(_Label.c_str());
            _Opened = true;
        }

        if (!_Opened)
        {
            SetLastRect(Rect_t());
            return;
        }

        bool open = true;
        bool shown;
        if (_Modal)
        {
            ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
            shown = ImGui::BeginPopupModal(_Label.c_str(), _Closable ? &open : nullptr, static_cast<ImGuiWindowFlags>(_Flags));
        }
        else
        {
            shown = ImGui::BeginPopup(_Label.c_str(), static_cast<ImGuiWindowFlags>(_Flags));
        }

        if (!shown)
        {
            // ImGui closed it (or never showed it): the source must know.
            _Opened = false;
            SetLastRect(Rect_t());
            if (wanted)
                _IsOpen.Set(context.Binding(), false);
            return;
        }

        const ImVec2 position = ImGui::GetWindowPos();
        const ImVec2 size     = ImGui::GetWindowSize();
        SetLastRect(Rect_t{position, ImVec2(position.x + size.x, position.y + size.y)});

        if (wanted)
        {
            for (const auto &child : Children())
                child->Draw(context);
        }
        else
        {
            // The source closed it. Closed here, so that opening it again in the next frame is a new opening.
            ImGui::CloseCurrentPopup();
            _Opened = false;
        }
        ImGui::EndPopup();
    }

  private:
    Bound_t<bool> _IsOpen;
    Bound_t<std::string> _Title;
    bool _Modal    = false;
    bool _Closable = true;
    int _Flags     = 0;

    bool _Opened = false; // OpenPopup was called and ImGui did not report it closed since.
    std::string _Label;
};

} // namespace

void RegisterPopup(ControlRegistry_t &registry)
{
    registry.Register<Popup_t>("Popup");
}

} // namespace OverlayUi::Details
