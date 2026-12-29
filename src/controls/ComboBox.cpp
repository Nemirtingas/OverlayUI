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
#include "SimpleControl.h"

#include <OverlayUi/Path.h>
#include <OverlayUi/UiQueue.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace OverlayUi::Details
{

namespace
{

// A drop down list: the selected item in the box, the items in a popup.
//  - Items:         binding to a list of the ViewModel (`List("Modes", &_Modes)`): scalars (the text of an item is the value as a String) or ViewModels
//                   (see DisplayMember). It is read again on every frame.
//  - Options:       literal text, the items separated by '|' ("Low|Medium|High"), used when Items is not given.
//  - DisplayMember: literal path (Path_t: "Name") read in an item to get its text, for a list of ViewModels. Empty (default): the item itself.
//  - SelectedIndex: bindable integer, the index of the selected item, -1 for none (default). TwoWay: gets the choice of the user.
//  - SelectedItem:  bindable value, TwoWay: the selected item itself (a scalar; the item of a list of ViewModels is a borrowed value that a property
//                   can rarely take). When it is bound it decides the selection (the first item equal to it; none when there is none) and
//                   SelectedIndex is only written. With neither bound the control keeps the choice itself.
//  - Enabled, Width, Tooltip: see SimpleControl.h.
// The items are drawn with ImGuiListClipper: a long list is cheap.
class ComboBox_t final : public SimpleControl_t
{
  public:
    static void Declare(ControlTypeBuilder_t<ComboBox_t> &type)
    {
        type.Property("Items", &ComboBox_t::_Items).Describe("Binding to a list of the ViewModel");
        type.Property("Options", &ComboBox_t::_Options).Describe("The items as a text separated by '|' (when Items is not given)");
        type.Property("DisplayMember", &ComboBox_t::_DisplayMember).Describe("Path read in an item (a ViewModel) to get its text");
        type.Property("SelectedIndex", &ComboBox_t::_SelectedIndex).Default(-1).Describe("Index of the selected item, -1 for none. Bind it TwoWay");
        type.Property("SelectedItem", &ComboBox_t::_SelectedItem).Describe("The selected item. Bind it TwoWay; it decides the selection when it is bound");
        DeclareCommon(type);
    }

    void SaveState(ControlState_t &state) const override
    {
        SimpleControl_t::SaveState(state);
        if (_EditedIndex)
            state.Set("SelectedIndex", Value_t(*_EditedIndex));
    }

    void RestoreState(const ControlState_t &state) override
    {
        SimpleControl_t::RestoreState(state);
        const Value_t *index = state.Find("SelectedIndex");
        if (index != nullptr && index->TryAsInt())
            _EditedIndex = static_cast<int>(*index->TryAsInt());
    }

  protected:
    void OnInitialized() override
    {
        if (!_Options.IsBound())
            _SplitOptions(_Options.Get(BindingContext_t()));

        if (!_DisplayMember.empty())
        {
            PathParseResult_t parsed = Path_t::Parse(_DisplayMember);
            if (parsed.Ok)
                _DisplayPath = std::move(parsed.Path);
            else
                ReportUiError((Origin() + ": ComboBox: DisplayMember \"" + _DisplayMember + "\": " + parsed.Error).c_str());
        }
    }

    void OnDraw(const DrawContext_t &context) override
    {
        const BindingContext_t &binding = context.Binding();

        if (_Options.IsBound())
        {
            std::string options = _Options.Get(binding);
            if (options != _SplitSource)
                _SplitOptions(std::move(options));
        }

        const Value_t itemsValue = _Items.Get(binding);
        const IList_t *list      = itemsValue.AsList();
        const size_t count       = list != nullptr ? list->Count() : _OptionValues.size();
        const auto itemAt        = [&](size_t index) -> Value_t { return list != nullptr ? list->At(index) : _OptionValues[index]; };

        int selected = -1;
        if (_SelectedItem.IsBound())
        {
            const Value_t item = _SelectedItem.Get(binding);
            for (size_t index = 0; index < count && !item.IsNull(); ++index)
            {
                if (itemAt(index) == item)
                {
                    selected = static_cast<int>(index);
                    break;
                }
            }
        }
        else
        {
            selected = ReadEditable(_SelectedIndex, _EditedIndex, binding);
        }
        if (selected < 0 || static_cast<size_t>(selected) >= count)
            selected = -1;

        const std::string preview = selected >= 0 ? DisplayText(_TextOf(itemAt(static_cast<size_t>(selected)))) : std::string();

        BeginItem(context);
        const float width = WidthOf(context);
        if (width != 0.0f)
            ImGui::SetNextItemWidth(width);

        int chosen  = -1;
        bool opened = ImGui::BeginCombo(HiddenLabel(), preview.c_str());
        if (opened)
        {
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(count));
            if (selected >= 0)
                clipper.IncludeItemByIndex(selected);
            while (clipper.Step())
            {
                for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
                {
                    ImGui::PushID(index);
                    // The text whole (a "##" in a name is not the end of the label), and an identifier that does not depend on it.
                    _ItemLabel.clear();
                    AppendDisplayText(_ItemLabel, _TextOf(itemAt(static_cast<size_t>(index))));
                    _ItemLabel += "###item";
                    if (ImGui::Selectable(_ItemLabel.c_str(), index == selected))
                        chosen = index;
                    if (index == selected)
                        ImGui::SetItemDefaultFocus();
                    ImGui::PopID();
                }
            }
            ImGui::EndCombo();
        }
        EndItem(context);

        if (chosen >= 0)
        {
            WriteEditable(_SelectedIndex, _EditedIndex, binding, chosen);
            if (_SelectedItem.IsBound())
                _SelectedItem.Set(binding, itemAt(static_cast<size_t>(chosen)));
        }
    }

  private:
    // The text of an item: the item, or the member of it that DisplayMember designates.
    std::string _TextOf(const Value_t &item) const
    {
        if (_DisplayPath.IsEmpty())
            return item.TryAsString().value_or(std::string());

        const PathResult_t result = _DisplayPath.Resolve(item);
        return result.Ok() ? result.Value.TryAsString().value_or(std::string()) : std::string();
    }

    void _SplitOptions(std::string options)
    {
        _SplitSource = std::move(options);
        _OptionValues.clear();
        if (_SplitSource.empty())
            return;

        size_t begin = 0;
        while (true)
        {
            const size_t end = _SplitSource.find('|', begin);
            _OptionValues.emplace_back(_SplitSource.substr(begin, end == std::string::npos ? std::string::npos : end - begin));
            if (end == std::string::npos)
                break;
            begin = end + 1;
        }
    }

    Bound_t<Value_t> _Items;
    Bound_t<std::string> _Options; // A literal, a binding or a translated text: split again when it changes.
    std::string _SplitSource;
    std::string _DisplayMember;
    Bound_t<int> _SelectedIndex = -1;
    Bound_t<Value_t> _SelectedItem;

    std::vector<Value_t> _OptionValues;
    std::string _ItemLabel;
    Path_t _DisplayPath;
    std::optional<int> _EditedIndex;
};

} // namespace

void RegisterComboBox(ControlRegistry_t &registry)
{
    registry.Register<ComboBox_t>("ComboBox");
}

} // namespace OverlayUi::Details
