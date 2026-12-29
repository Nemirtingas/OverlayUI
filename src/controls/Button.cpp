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
#include "SimpleControl.h"
#include "SvgImage.h"

#include <OverlayUi/UiQueue.h>
#include <OverlayUi/ViewModel.h>

#include <algorithm>
#include <string>

namespace OverlayUi::Details
{

namespace
{

// A push button that runs a command of the ViewModel.
//  - Text:             bindable label.
//  - Command:          binding to a command of a ViewModel ({Binding Send}). The button runs it when it is clicked, with CommandParameter. A button without a
//                      command, or whose command cannot be found, is disabled.
//  - CommandParameter: bindable value handed to the command (to its predicate too). Null when absent.
//  - Icon:             literal name of an SVG source of the host (UiHost_t::Svgs), drawn at the size of the font before the label, in the color of the
//                      text (its pixels are multiplied by it: a white icon takes exactly that color, disabled included). Without Text the button is a
//                      square of the frame height. A missing source draws the button without its icon and is reported once, like the `Svg` control.
//  - Enabled, Width, Tooltip: see SimpleControl.h. The button is also disabled while Command_t::CanExecute(parameter) is false; the predicate is
//                      asked again on every frame.
class Button_t final : public SimpleControl_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Button_t> &type)
    {
        type.Property("Text", &Button_t::_Text).Describe("The label");
        type.Property("IsSelected", &Button_t::_IsSelected).Describe("Highlights the current navigation choice without disabling its command");
        type.Property("CopyText", &Button_t::_CopyText).Describe("Text copied to the clipboard on click");
        type.Property("Command", &Button_t::_Command).Describe("Binding to the command run on a click; the button is disabled when it cannot execute");
        type.Property("CommandParameter", &Button_t::_CommandParameter).Describe("Value handed to the command and to its CanExecute");
        type.Reference<SvgSourceRef_t>("Icon", &Button_t::_Icon, ResolveSvgSource)
            .Describe(
                "The name of an SVG source registered by the host (UiHost_t::Svgs), drawn before the label in the text color; without Text the "
                "button is square");
        DeclareCommon(type);
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const BindingContext_t &binding = context.Binding();

        const Value_t commandValue = _Command.Get(binding);
        const Command_t *command   = commandValue.AsCommand();
        if (command == nullptr && !commandValue.IsNull() && !_ReportedWrongType)
        {
            _ReportedWrongType = true;
            ReportUiError((Origin() + ": Button: Command is a " + ToString(commandValue.Type()) + ", not a command").c_str());
        }

        // Borrowed values (the command, a ViewModel as parameter) live for this frame only.
        const Value_t parameter = _CommandParameter.Get(binding);
        const bool canExecute   = command != nullptr && command->CanExecute(parameter);
        const std::string text  = _Text.Get(binding);

        BeginItem(context, !canExecute);
        const bool selected = _IsSelected.Get(binding);
        if (selected)
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        const bool pressed = _Icon == nullptr ? ImGui::Button(Label(text), ImVec2(WidthOf(context), 0.0f)) : _DrawWithIcon(context, text);
        if (selected)
            ImGui::PopStyleColor();
        EndItem(context);

        // After the view was drawn: the command may change anything the model holds (a list being walked, the element this button is in).
        if (pressed && (_CopyText.IsBound() || !_CopyText.Literal().empty()))
            ImGui::SetClipboardText(_CopyText.Get(binding).c_str());
        if (pressed && command != nullptr)
            context.Defer([command, parameter]() { command->Execute(parameter); });
    }

  private:
    // The button of an `Icon`: an ImGui button without label, then the icon and the text drawn over it, centered as one group (ButtonTextAlign).
    bool _DrawWithIcon(const DrawContext_t &context, const std::string &text)
    {
        const ImGuiStyle &style = ImGui::GetStyle();
        const float frame       = ImGui::GetFrameHeight();
        const float icon        = ImGui::GetFontSize();
        const ImVec2 textSize   = text.empty() ? ImVec2(0.0f, 0.0f) : ImGui::CalcTextSize(text.data(), text.data() + text.size());
        const float content     = icon + (text.empty() ? 0.0f : style.ItemInnerSpacing.x + textSize.x);
        float width             = WidthOf(context);
        if (width == 0.0f)
            width = text.empty() ? frame : style.FramePadding.x * 2.0f + content;
        const bool pressed = ImGui::Button(HiddenLabel(), ImVec2(width, frame));

        const ImVec2 min   = ImGui::GetItemRectMin();
        const ImVec2 max   = ImGui::GetItemRectMax();
        const float inside = max.x - min.x - (text.empty() ? 0.0f : style.FramePadding.x * 2.0f);
        const float x      = min.x + (text.empty() ? 0.0f : style.FramePadding.x) + std::max(0.0f, inside - content) * (text.empty() ? 0.5f : style.ButtonTextAlign.x);
        const float y      = min.y + (max.y - min.y - icon) * 0.5f;
        const ImU32 color  = ImGui::GetColorU32(ImGuiCol_Text);
        ImDrawList *draw   = ImGui::GetWindowDrawList();

        std::string problems;
        const ImageRef_t image = _IconImage.Update(*_Icon, {}, icon, icon, problems);
        _IconProblems.Report(Origin(), problems);
        if (image.IsValid())
            draw->AddImage(ImTextureRef(image.Texture), ImVec2(x, y), ImVec2(x + icon, y + icon), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), color);
        if (!text.empty())
            draw->AddText(ImVec2(x + icon + style.ItemInnerSpacing.x, min.y + (max.y - min.y - textSize.y) * 0.5f), color, text.data(), text.data() + text.size());
        return pressed;
    }

    std::shared_ptr<const SvgSourceRef_t> _Icon;
    SvgImage_t _IconImage;
    ProblemReport_t _IconProblems;
    Bound_t<std::string> _Text;
    Bound_t<bool> _IsSelected;
    Bound_t<std::string> _CopyText;
    Bound_t<Value_t> _Command;
    Bound_t<Value_t> _CommandParameter;

    bool _ReportedWrongType = false;
};

} // namespace

void RegisterButton(ControlRegistry_t &registry)
{
    registry.Register<Button_t>("Button");
}

} // namespace OverlayUi::Details
