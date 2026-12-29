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
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/ViewLoader.h>

#include <stdexcept>
#include <string>

namespace OverlayUi::Details
{

namespace
{

class TabControl_t;

// One tab of a TabControl: its header and its content. It is drawn by its TabControl (which tells it to select itself and reads back whether it is the
// visible one), so the two classes live in the same file and know each other.
//  - Header:   bindable text of the tab. The identity of the tab does not depend on it.
//  - Closable: shows a close button, which writes false to Visible (bind it TwoWay).
//  - Content:  one child control, drawn when the tab is the visible one.
// LastRect is the header of the tab.
class TabItem_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<TabItem_t> &type)
    {
        type.Property("Header", &TabItem_t::_Header).Describe("Text of the tab");
        type.Property("Closable", &TabItem_t::_Closable).Describe("Shows a close button, which sets Visible to false");
        type.Content("Content");
    }

    // The ImGui frame this tab was the visible one.
    bool IsActive() const { return _Active; }

  protected:
    void OnDraw(const DrawContext_t &context) override;

  private:
    friend class TabControl_t;

    Bound_t<std::string> _Header;
    bool _Closable = false;

    bool _Active            = false; // Set by OnDraw, read by the TabControl.
    bool _ForceSelect       = false; // Set by the TabControl before the draw.
    bool _ReportedMisplaced = false;
    std::string _Label;
};

// Tabs. The children are TabItems (anything else refuses the view). Only the visible tab draws its content.
//  - SelectedIndex: the index of the visible tab among the children (an invisible tab keeps its index). Bind it TwoWay: the property follows the
//                   user's clicks, and a change of the property selects the tab. Without it, the first tab is selected and the user decides. A value
//                   out of range selects nothing (ImGui keeps the current tab).
//  - Children:      the TabItems.
class TabControl_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<TabControl_t> &type)
    {
        type.Property("SelectedIndex", &TabControl_t::_SelectedIndex).Describe("Index of the visible tab; TwoWay to follow the user");
        type.Children("Children");
    }

    void SaveState(ControlState_t &state) const override
    {
        Control_t::SaveState(state);
        const int selected = _Pending >= 0 ? _Pending : _ActiveIndex;
        if (selected >= 0)
            state.Set("SelectedIndex", Value_t(static_cast<int64_t>(selected)));
    }

    void RestoreState(const ControlState_t &state) override
    {
        Control_t::RestoreState(state);
        const Value_t *selected = state.Find("SelectedIndex");
        if (selected != nullptr && selected->TryAsInt())
        {
            _Pending           = static_cast<int>(*selected->TryAsInt());
            _RestoredSelection = true;
        }
    }

  protected:
    void OnInitialized() override
    {
        _HasSelectedIndex = Description()->IsGiven("SelectedIndex");
        for (const auto &child : Children())
        {
            if (dynamic_cast<TabItem_t *>(child.get()) == nullptr)
                throw std::runtime_error(child->Origin() + ": a TabControl only holds TabItem children, not \"" + child->TypeName() + "\"");
        }
    }

    void OnDraw(const DrawContext_t &context) override
    {
        // 1. The source: a change of the property asks for a tab (the first read counts, so that a bound index starts the control on its tab).
        if (_HasSelectedIndex)
        {
            const int bound            = _SelectedIndex.Get(context.Binding());
            const BoundStatus_e status = _SelectedIndex.LastStatus();
            if ((status == BoundStatus_e::Literal || status == BoundStatus_e::Ok) && bound != _LastBound)
            {
                _LastBound = bound;
                if (!_RestoredSelection)
                    _Pending = bound;
            }
        }

        _RestoredSelection = false;

        if (!ImGui::BeginTabBar("##tabs", ImGuiTabBarFlags_None))
            return;

        int active = -1;
        int index  = 0;
        for (const auto &child : Children())
        {
            auto *tab         = static_cast<TabItem_t *>(child.get()); // Checked by OnInitialized.
            tab->_ForceSelect = index == _Pending;
            tab->_Active      = false;
            child->Draw(context);
            if (tab->_Active)
                active = index;
            ++index;
        }
        ImGui::EndTabBar();

        // 2. The tab ImGui shows. ImGui takes a requested selection into account one frame later: it is asked again until it is the visible one.
        if (_Pending >= 0)
        {
            if (active == _Pending || _Pending >= index)
                _Pending = -1;
        }
        else if (active >= 0 && _ActiveIndex >= 0 && active != _ActiveIndex && _HasSelectedIndex)
        {
            // The user chose another tab.
            if (_SelectedIndex.Set(context.Binding(), active) == BoundSetStatus_e::Ok)
                _LastBound = active;
        }

        if (active >= 0)
            _ActiveIndex = active;
    }

  private:
    Bound_t<int> _SelectedIndex;
    bool _HasSelectedIndex = false;

    int _LastBound          = -1000; // The last value read from the property (what the source asked for).
    bool _RestoredSelection = false;
    int _Pending            = -1; // The tab to select, until ImGui shows it.
    int _ActiveIndex        = -1; // The tab shown by the last frame.
};

void TabItem_t::OnDraw(const DrawContext_t &context)
{
    if (dynamic_cast<TabControl_t *>(Parent()) == nullptr)
    {
        if (!_ReportedMisplaced)
        {
            _ReportedMisplaced = true;
            ReportUiError((Origin() + ": a TabItem must be a child of a TabControl").c_str());
        }
        return;
    }

    _Label.clear();
    AppendDisplayText(_Label, _Header.Get(context.Binding()));
    _Label += "###tab";

    bool open                     = true;
    const ImGuiTabItemFlags flags = _ForceSelect ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
    const bool visible            = ImGui::BeginTabItem(_Label.c_str(), _Closable ? &open : nullptr, flags);
    SetLastRect(Rect_t{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()});

    if (visible)
    {
        _Active = true;
        for (const auto &child : Children())
            child->Draw(context);
        ImGui::EndTabItem();
    }

    if (!open)
        WriteVisible(context, false);
}

} // namespace

void RegisterTabControl(ControlRegistry_t &registry)
{
    registry.Register<TabControl_t>("TabControl");
    registry.Register<TabItem_t>("TabItem");
}

} // namespace OverlayUi::Details
