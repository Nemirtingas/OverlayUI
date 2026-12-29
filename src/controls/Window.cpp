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
#include <algorithm>
#include <OverlayUi/ViewLoader.h>

#include "ImGuiInternal.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace OverlayUi::Details
{

namespace
{

// A top level ImGui window.
//  - Title:    bindable text. The ImGui identity of the window does not depend on it ("Title###<view id>/<Name or JSON pointer>"): the window keeps its
//              position and size when the title changes, and two views can have windows of the same title.
//  - Visible:  (base property) TwoWay to let the close button write false to the ViewModel; with a literal the window just stays closed.
//  - Closable: shows the close button (default true).
//  - Size, Position: initial size and position ([w, h], [x, y]), literals applied the first time the window appears (ImGuiCond_FirstUseEver); then
//              the user moves and resizes it, and ImGui remembers it under its identity.
//  - X, Y, Width, Height: the same, bindable, one number per axis (a pair type would need a new Bound_t<ImVec2>; an axis can also be bound alone: bind
//              Y and the window keeps the X the user gave it). A bound value is applied (ImGuiCond_Always) on every frame where it differs from the
//              last one applied, so the window follows its ViewModel (a notification placed by the host) and the user can still move it in between.
//              An unavailable binding (Unset, Failed) applies nothing. A bound axis wins over the literal on its axis.
//  - Flags:    ImGui window flags by name ("NoResize", "NoTitleBar"...).
//  - Content:  one child control.
class Window_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Window_t> &type)
    {
        type.Property("KeepBehind", &Window_t::_KeepBehind).Default(false).Describe("Keep this window behind all other windows");
        type.Property("Title", &Window_t::_Title).Describe("Title bar text");
        type.Property("NoBackground", &Window_t::_NoBackground).Default(false).Describe("Hide window background (bindable)");
        type.Property("NoDecoration", &Window_t::_NoDecoration).Default(false).Describe("Hide window decorations (bindable)");
        type.Property("Closable", &Window_t::_Closable).Default(true).Describe("Shows the close button, which sets Visible to false");
        type.Property("Size", &Window_t::_Size).Describe("Initial size [width, height], applied the first time the window appears");
        type.Property("Position", &Window_t::_Position).Describe("Initial position [x, y], applied the first time the window appears");
        type.Property("X", &Window_t::_X).Describe("Position of the left edge, applied whenever the value changes (bindable)");
        type.Property("Y", &Window_t::_Y).Describe("Position of the top edge, applied whenever the value changes (bindable)");
        type.Property("RememberPlacement", &Window_t::_RememberPlacement).Default(true).Describe("Save and restore placement by name; disable for a fully responsive layout");
        type.Property("ConstrainToViewport", &Window_t::_ConstrainToViewport)
            .Describe("Keeps the window visible after a display-size change; opt-in to preserve canvas-style hosts");
        type.Property("Width", &Window_t::_Width).Describe("Width, applied whenever the value changes (bindable); 0 fits the content");
        type.Property("Height", &Window_t::_Height).Describe("Height, applied whenever the value changes (bindable); 0 fits the content");
        type.Flags(
                "Flags",
                &Window_t::_Flags,
                {
                    {"NoTitleBar", ImGuiWindowFlags_NoTitleBar},
                    {"NoResize", ImGuiWindowFlags_NoResize},
                    {"NoMove", ImGuiWindowFlags_NoMove},
                    {"NoScrollbar", ImGuiWindowFlags_NoScrollbar},
                    {"NoScrollWithMouse", ImGuiWindowFlags_NoScrollWithMouse},
                    {"NoCollapse", ImGuiWindowFlags_NoCollapse},
                    {"AlwaysAutoResize", ImGuiWindowFlags_AlwaysAutoResize},
                    {"NoBackground", ImGuiWindowFlags_NoBackground},
                    {"NoSavedSettings", ImGuiWindowFlags_NoSavedSettings},
                    {"NoMouseInputs", ImGuiWindowFlags_NoMouseInputs},
                    {"MenuBar", ImGuiWindowFlags_MenuBar},
                    {"HorizontalScrollbar", ImGuiWindowFlags_HorizontalScrollbar},
                    {"NoFocusOnAppearing", ImGuiWindowFlags_NoFocusOnAppearing},
                    {"NoBringToFrontOnFocus", ImGuiWindowFlags_NoBringToFrontOnFocus},
                    {"AlwaysVerticalScrollbar", ImGuiWindowFlags_AlwaysVerticalScrollbar},
                    {"AlwaysHorizontalScrollbar", ImGuiWindowFlags_AlwaysHorizontalScrollbar},
                    {"NoNavInputs", ImGuiWindowFlags_NoNavInputs},
                    {"NoNavFocus", ImGuiWindowFlags_NoNavFocus},
                    {"UnsavedDocument", ImGuiWindowFlags_UnsavedDocument},
                    {"NoNav", ImGuiWindowFlags_NoNav},
                    {"NoDecoration", ImGuiWindowFlags_NoDecoration},
                    {"NoInputs", ImGuiWindowFlags_NoInputs},
                })
            .Describe("ImGui window flags");
        type.Content("Content");
    }

  protected:
    void SaveState(ControlState_t &state) const override
    {
        Control_t::SaveState(state);
        if (_HasSavedPlacement && _RememberPlacement)
        {
            state.Set("WindowX", Value_t(_SavedPosition.x));
            state.Set("WindowY", Value_t(_SavedPosition.y));
            state.Set("WindowWidth", Value_t(_SavedSize.x));
            state.Set("WindowHeight", Value_t(_SavedSize.y));
        }
    }

    void RestoreState(const ControlState_t &state) override
    {
        Control_t::RestoreState(state);
        if (!_RememberPlacement)
            return;
        const auto *x = state.Find("WindowX");
        const auto *y = state.Find("WindowY");
        const auto *w = state.Find("WindowWidth");
        const auto *h = state.Find("WindowHeight");
        if (x && y && w && h && x->TryAsDouble() && y->TryAsDouble() && w->TryAsDouble() && h->TryAsDouble())
        {
            _SavedPosition       = ImVec2(static_cast<float>(x->AsDouble()), static_cast<float>(y->AsDouble()));
            _SavedSize           = ImVec2(static_cast<float>(w->AsDouble()), static_cast<float>(h->AsDouble()));
            _HasSavedPlacement   = true;
            _ApplySavedPlacement = true;
        }
    }

    void OnInitialized() override
    {
        _HasSize     = Description()->IsGiven("Size");
        _HasPosition = Description()->IsGiven("Position");
        _HasX        = Description()->IsGiven("X");
        _HasY        = Description()->IsGiven("Y");
        _HasWidth    = Description()->IsGiven("Width");
        _HasHeight   = Description()->IsGiven("Height");
    }

    void OnDraw(const DrawContext_t &context) override
    {
        // The label is rebuilt in a buffer kept from frame to frame: no allocation once it is large enough (beyond the copy of a long title).
        const std::string title = _Title.Get(context.Binding());
        const std::string &id   = Name().empty() ? Origin() : Name();
        _Label.clear();
        AppendDisplayText(_Label, title); // A title with "##" is shown whole (DisplayText.h); the identity is what follows "###".
        _Label.append("###");
        _Label.append(context.ViewId().data(), context.ViewId().size());
        _Label.push_back('/');
        _Label.append(id);
        if (Name().empty())
        {
            _Label.push_back('/');
            _Label.append(InstanceId());
        }
        if (context.InItemScope())
        {
            _Label.push_back('/');
            _Label.append(std::to_string(ImGui::GetID(id.c_str())));
        }

        _ApplyPlacement(context.Binding());
        if (_ApplySavedPlacement)
        {
            ImGui::SetNextWindowPos(_SavedPosition, ImGuiCond_Always);
            ImGui::SetNextWindowSize(_SavedSize, ImGuiCond_Always);
            _ApplySavedPlacement = false;
        }

        bool open            = true;
        const auto display   = ImGui::GetIO().DisplaySize;
        const bool constrain = _ConstrainToViewport && display.x > 0 && display.y > 0;
        if (constrain)
            ImGui::SetNextWindowSizeConstraints(ImVec2(1, 1), display);
        const auto flags = static_cast<ImGuiWindowFlags>(
            _Flags | (_NoDecoration.Get(context.Binding()) ? ImGuiWindowFlags_NoDecoration : 0) | (_NoBackground.Get(context.Binding()) ? ImGuiWindowFlags_NoBackground : 0));
        const bool expanded = ImGui::Begin(_Label.c_str(), _Closable ? &open : nullptr, flags);
        if (_KeepBehind)
            ImGui::BringWindowToDisplayBack(ImGui::GetCurrentWindow());
        ImVec2 position   = ImGui::GetWindowPos();
        const ImVec2 size = ImGui::GetWindowSize();
        if (constrain)
        {
            position.x = std::clamp(position.x, 0.0f, std::max(0.0f, display.x - size.x));
            position.y = std::clamp(position.y, 0.0f, std::max(0.0f, display.y - size.y));
            ImGui::SetWindowPos(position);
        }
        SetLastRect(Rect_t{position, ImVec2(position.x + size.x, position.y + size.y)});
        _SavedPosition     = position;
        _SavedSize         = size;
        _HasSavedPlacement = true;

        if (expanded)
        {
            for (const auto &child : Children())
                child->Draw(context);
        }
        ImGui::End();

        if (!open)
            WriteVisible(context, false);
    }

  private:
    bool _ConstrainToViewport = false;
    bool _RememberPlacement   = true;
    // The value of a bound axis when it changed since the last time it was applied (the first read counts as a change). `value` is only set then.
    static bool _TakeChange(const Bound_t<float> &bound, bool given, const BindingContext_t &context, float &applied, float &value)
    {
        if (!given)
            return false;

        const float read           = bound.Get(context);
        const BoundStatus_e status = bound.LastStatus();
        if ((status != BoundStatus_e::Literal && status != BoundStatus_e::Ok) || std::isnan(read) || read == applied)
            return false;

        applied = read;
        value   = read;
        return true;
    }

    // Issues the SetNextWindow* calls of the frame: a bound value that changed (ImGuiCond_Always, the other axis kept as it is), otherwise the literal
    // (ImGuiCond_FirstUseEver). At most one call per frame and kind, so that the last one cannot override the first by accident.
    void _ApplyPlacement(const BindingContext_t &binding)
    {
        // The window of the previous frames (null the first time): the axis that is not changing keeps what the user made of it.
        const ImGuiWindow *existing = ImGui::FindWindowByName(_Label.c_str());

        float x = 0.0f, y = 0.0f;
        const bool moveX = _TakeChange(_X, _HasX, binding, _AppliedX, x);
        const bool moveY = _TakeChange(_Y, _HasY, binding, _AppliedY, y);
        if (moveX || moveY)
        {
            if (!moveX)
                x = existing != nullptr ? existing->Pos.x : (_HasPosition ? _Position.x : kImGuiDefaultPosition);
            if (!moveY)
                y = existing != nullptr ? existing->Pos.y : (_HasPosition ? _Position.y : kImGuiDefaultPosition);
            ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
        }
        else if (_HasPosition)
        {
            ImGui::SetNextWindowPos(_Position, ImGuiCond_FirstUseEver);
        }

        float width = 0.0f, height = 0.0f;
        const bool resizeX = _TakeChange(_Width, _HasWidth, binding, _AppliedWidth, width);
        const bool resizeY = _TakeChange(_Height, _HasHeight, binding, _AppliedHeight, height);
        if (resizeX || resizeY)
        {
            if (!resizeX)
                width = existing != nullptr ? existing->SizeFull.x : (_HasSize ? _Size.x : 0.0f);
            if (!resizeY)
                height = existing != nullptr ? existing->SizeFull.y : (_HasSize ? _Size.y : 0.0f);
            ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
        }
        else if (_HasSize)
        {
            ImGui::SetNextWindowSize(_Size, ImGuiCond_FirstUseEver);
        }
    }

    // Where ImGui puts a window that has no position yet.
    static constexpr float kImGuiDefaultPosition = 60.0f;
    static constexpr float kNotApplied           = std::numeric_limits<float>::quiet_NaN();

    Bound_t<std::string> _Title;
    bool _KeepBehind = false;
    bool _Closable   = true;
    Bound_t<bool> _NoDecoration;
    Bound_t<bool> _NoBackground;
    ImVec2 _Size;
    ImVec2 _Position;
    Bound_t<float> _X;
    Bound_t<float> _Y;
    Bound_t<float> _Width;
    Bound_t<float> _Height;
    int _Flags = 0;

    bool _HasSize        = false;
    bool _HasPosition    = false;
    bool _HasX           = false;
    bool _HasY           = false;
    bool _HasWidth       = false;
    bool _HasHeight      = false;
    float _AppliedX      = kNotApplied;
    float _AppliedY      = kNotApplied;
    float _AppliedWidth  = kNotApplied;
    float _AppliedHeight = kNotApplied;
    ImVec2 _SavedPosition{};
    ImVec2 _SavedSize{};
    bool _HasSavedPlacement   = false;
    bool _ApplySavedPlacement = false;
    std::string _Label;
};

} // namespace

void RegisterWindow(ControlRegistry_t &registry)
{
    registry.Register<Window_t>("Window");
}

} // namespace OverlayUi::Details
