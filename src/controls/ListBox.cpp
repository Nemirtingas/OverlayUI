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

#include <OverlayUi/ViewModel.h>

#include <algorithm>

namespace OverlayUi::Details
{

namespace
{

// A scrolling frame (ImGui::BeginListBox) with one selectable row per element of a list, each drawn with the template (see ItemsHost_t for the
// instances, the keys, the clipping and the state).
//  - Items, ItemTemplate, ItemHeight, ClipThreshold: as ItemsControl. Always vertical.
//  - SelectedIndex:  bindable integer, -1 for none. The row clicked is written with TwoWay. When it is bound it is the selection.
//  - SelectedItem:   bindable value: the element selected (what the list gives: a ViewModel, or a string...), written with TwoWay. It is the selection when
//                    SelectedIndex is not bound. A ViewModel as the element needs a property that accepts one.
//                    With neither bound the control keeps its selection itself, by the key of the element (so it follows the element when the list
//                    changes), and a literal SelectedIndex is the initial selection. A OneWay binding is not written: the source decides.
//  - DoubleClickCommand: bindable command, run when a row is double clicked, if it can execute.
//  - CommandParameter:   its parameter, read in the data context of the element (`{Binding Id}`); the element itself when absent.
//  - Width, Height:      pixels of the frame; 0: the available width, about seven rows.
// The click, the selection and the command are handled after the row was drawn, so that they may change the list.
class ListBox_t final : public ItemsHost_t
{
  public:
    static void Declare(ControlTypeBuilder_t<ListBox_t> &type)
    {
        DeclareItems(type);
        type.Property("SelectedIndex", &ListBox_t::_SelectedIndex).Default(-1).Describe("Index of the selected element, -1 for none; written with TwoWay");
        type.Property("SelectedItem", &ListBox_t::_SelectedItem).Describe("The selected element; written with TwoWay. Used when SelectedIndex is not bound");
        type.Property("DoubleClickCommand", &ListBox_t::_DoubleClickCommand).Describe("The command run when a row is double clicked");
        type.Property("CommandParameter", &ListBox_t::_CommandParameter).Describe("Its parameter, read in the data context of the element; the element itself when absent");
        type.Property("Width", &ListBox_t::_Width).Default(0.0f).Describe("Pixels; 0: the available width");
        type.Property("Height", &ListBox_t::_Height).Default(0.0f).Describe("Pixels; 0: about seven rows");
    }

    void SaveState(ControlState_t &state) const override
    {
        ItemsHost_t::SaveState(state);
        if (_HasLocalSelection)
            state.Set("SelectedKey", _LocalSelection);
    }

    void RestoreState(const ControlState_t &state) override
    {
        ItemsHost_t::RestoreState(state);
        if (const Value_t *key = state.Find("SelectedKey"))
        {
            if (key->Type() == ValueType_e::Int || key->Type() == ValueType_e::String)
            {
                _LocalSelection    = *key;
                _HasLocalSelection = true;
                _InitialApplied    = true;
            }
        }
    }

  protected:
    void OnInitialized() override { _HasParameter = Description()->IsGiven("CommandParameter"); }

    void OnDraw(const DrawContext_t &context) override
    {
        if (ImGui::BeginListBox("##list", ImVec2(_Width, _Height)))
        {
            DrawElements(context, false);
            ImGui::EndListBox();
        }
        _FrameItem = Value_t(); // Borrowed: not kept beyond the frame.
    }

    void OnBeginElements(const DrawContext_t &listContext, const IList_t &list, size_t count) override
    {
        if (_SelectedIndex.IsBound())
        {
            _Mode       = Mode_e::Index;
            _FrameIndex = _SelectedIndex.Get(listContext.Binding());
        }
        else if (_SelectedItem.IsBound())
        {
            _Mode      = Mode_e::Item;
            _FrameItem = _SelectedItem.Get(listContext.Binding());
        }
        else
        {
            _Mode = Mode_e::Local;
            // A literal SelectedIndex is the initial selection, once the list has that element.
            const int initial = _SelectedIndex.Literal();
            if (!_InitialApplied && initial >= 0 && static_cast<size_t>(initial) < count)
            {
                const Value_t key = list.KeyAt(static_cast<size_t>(initial));
                if (key.Type() == ValueType_e::Int || key.Type() == ValueType_e::String)
                {
                    _LocalSelection    = key;
                    _HasLocalSelection = true;
                }
                _InitialApplied = true;
            }
        }
    }

    void OnDrawElement(const Element_t &element) override
    {
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        float rowHeight     = FixedItemHeight() > 0.0f ? (std::max)(FixedItemHeight() - spacing, 1.0f) : element.Instance.Height;
        rowHeight           = (std::max)(rowHeight, ImGui::GetTextLineHeight());

        // The row first (under the instance, which may have buttons of its own: they win the hover), then the instance over it.
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::Selectable("##row", _IsSelected(element), ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_AllowOverlap, ImVec2(0.0f, rowHeight));
        const bool doubleClicked = pressed && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        const float rowEndY      = ImGui::GetCursorScreenPos().y;

        ImGui::SetCursorScreenPos(start);
        ImGui::BeginGroup();
        element.Instance.Control->Draw(element.Context);
        ImGui::EndGroup();
        element.Instance.Height = ImGui::GetItemRectSize().y;

        // The row is taller than its instance: it keeps its place.
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        if (rowEndY > cursor.y)
        {
            ImGui::SetCursorScreenPos(ImVec2(cursor.x, rowEndY - spacing));
            ImGui::Dummy(ImVec2(0.0f, 0.0f));
        }

        if (pressed)
            _Select(element);
        if (doubleClicked)
            _Activate(element);
    }

  private:
    enum class Mode_e
    {
        Local,
        Index,
        Item,
    };

    bool _IsSelected(const Element_t &element) const
    {
        switch (_Mode)
        {
            case Mode_e::Index: return _FrameIndex >= 0 && static_cast<size_t>(_FrameIndex) == element.Index;
            case Mode_e::Item: return !_FrameItem.IsNull() && _FrameItem == element.Value;
            default: return _HasLocalSelection && _LocalSelection == element.Key;
        }
    }

    void _Select(const Element_t &element)
    {
        switch (_Mode)
        {
            case Mode_e::Index: _SelectedIndex.Set(element.ListContext.Binding(), static_cast<int>(element.Index)); break;
            case Mode_e::Item: _SelectedItem.Set(element.ListContext.Binding(), element.Value); break;
            default:
                _LocalSelection    = element.Key;
                _HasLocalSelection = true;
                _InitialApplied    = true;
                break;
        }
    }

    void _Activate(const Element_t &element)
    {
        const Value_t command = _DoubleClickCommand.Get(element.ListContext.Binding());
        const Command_t *run  = command.AsCommand();
        if (run == nullptr)
            return;

        const Value_t parameter = _HasParameter ? _CommandParameter.Get(element.Context.Binding()) : element.Value;
        // After the view was drawn: the command may change the list this control is walking. Execute asks the predicate again, at that time.
        if (run->CanExecute(parameter))
            element.ListContext.Defer([run, parameter]() { run->Execute(parameter); });
    }

    Bound_t<int> _SelectedIndex;
    Bound_t<Value_t> _SelectedItem;
    Bound_t<Value_t> _DoubleClickCommand;
    Bound_t<Value_t> _CommandParameter;
    float _Width  = 0.0f;
    float _Height = 0.0f;

    bool _HasParameter = false;

    // The selection when nothing is bound: the key of the element.
    Value_t _LocalSelection;
    bool _HasLocalSelection = false;
    bool _InitialApplied    = false;

    // What the frame read (valid for the frame only).
    Mode_e _Mode    = Mode_e::Local;
    int _FrameIndex = -1;
    Value_t _FrameItem;
};

} // namespace

void RegisterListBox(ControlRegistry_t &registry)
{
    registry.Register<ListBox_t>("ListBox");
}

} // namespace OverlayUi::Details
