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

#include "ImGuiInternal.h"
#include "TextInput.h"

#include <OverlayUi/UiQueue.h>
#include <OverlayUi/ViewModel.h>

namespace OverlayUi::Details
{

namespace
{

struct CallbackData_t
{
    std::string *Buffer;
    int MaxLength;
};

// Grows the std::string behind the ImGui buffer (what imgui_stdlib does), and cuts what the user typed beyond MaxLength.
int InputCallback(ImGuiInputTextCallbackData *data)
{
    auto *user = static_cast<CallbackData_t *>(data->UserData);

    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize)
    {
        user->Buffer->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = user->Buffer->data();
    }
    else if (data->EventFlag == ImGuiInputTextFlags_CallbackEdit && user->MaxLength > 0 && data->BufTextLen > user->MaxLength)
    {
        // Not in the middle of a UTF-8 sequence.
        int cut = user->MaxLength;
        while (cut > 0 && (static_cast<unsigned char>(data->Buf[cut]) & 0xC0) == 0x80)
            --cut;
        data->DeleteChars(cut, data->BufTextLen - cut);
    }
    return 0;
}

} // namespace

void TextInput_t::Clear()
{
    AssertInAnyUiQueue();
    _ClearPending = true;
}

void TextInput_t::SaveState(ControlState_t &state) const
{
    SimpleControl_t::SaveState(state);
    if (_Edited)
        state.Set("Text", Value_t(*_Edited));
}

void TextInput_t::RestoreState(const ControlState_t &state)
{
    SimpleControl_t::RestoreState(state);
    const Value_t *text = state.Find("Text");
    if (text != nullptr && text->Type() == ValueType_e::String)
        _Edited = text->AsString();
}

void TextInput_t::DrawInput(const DrawContext_t &context, bool multiline, ImGuiInputTextFlags extraFlags, const std::string *hint, float height, const Submit_t *submit)
{
    const BindingContext_t &binding = context.Binding();

    // While the widget is active (the user is typing) the buffer is not replaced: the caret and the selection stay where they are.
    const bool active = ImGui::GetActiveID() == ImGui::GetID(HiddenLabel());
    if (_ClearPending)
    {
        _Buffer.clear();
        WriteEditable(_Text, _Edited, binding, _Buffer);
        const ImGuiID id = ImGui::GetID(HiddenLabel());
        if (auto *state = ImGui::GetInputTextState(id))
            state->ReloadUserBufAndMoveToEnd();
        // A button can deactivate the editor before its command resets the model.
        // Discard that pending writeback, otherwise ImGui restores the sent message.
        if (GImGui->InputTextDeactivatedState.ID == id)
            GImGui->InputTextDeactivatedState.ID = 0;
        _ClearPending = false;
    }
    else if (!active)
        _Buffer = ReadEditable(_Text, _Edited, binding);

    ImGuiInputTextFlags flags = extraFlags | ImGuiInputTextFlags_CallbackResize;
    if (_MaxLength > 0)
        flags |= ImGuiInputTextFlags_CallbackEdit;
    if (_ReadOnly.Get(binding))
        flags |= ImGuiInputTextFlags_ReadOnly;
    CallbackData_t data{&_Buffer, _MaxLength};

    BeginItem(context);
    const float width = WidthOf(context);
    bool changed      = false;
    if (multiline)
    {
        changed = ImGui::InputTextMultiline(HiddenLabel(), _Buffer.data(), _Buffer.capacity() + 1, ImVec2(width, height), flags, &InputCallback, &data);
    }
    else
    {
        if (width != 0.0f)
            ImGui::SetNextItemWidth(width);
        if (hint != nullptr)
            changed = ImGui::InputTextWithHint(HiddenLabel(), hint->c_str(), _Buffer.data(), _Buffer.capacity() + 1, flags, &InputCallback, &data);
        else
            changed = ImGui::InputText(HiddenLabel(), _Buffer.data(), _Buffer.capacity() + 1, flags, &InputCallback, &data);
    }

    // Enter in the box that had the focus when the frame began (a read only box edits nothing and submits nothing). ImGui releases the focus on Enter;
    // the box asks for it again, so that the user types the next line.
    const bool enter = submit != nullptr && submit->Command != nullptr && active && !multiline && (flags & ImGuiInputTextFlags_ReadOnly) == 0 &&
                       (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    if (enter)
        ImGui::SetKeyboardFocusHere(-1);

    EndItem(context);

    if (changed)
        WriteEditable(_Text, _Edited, binding, _Buffer);

    if (enter)
        _Submit(context, *submit);
}

void TextInput_t::_Submit(const DrawContext_t &context, const Submit_t &submit)
{
    const BindingContext_t &binding = context.Binding();

    // Borrowed from the model for this frame: kept in the deferred action only until the end of the draw.
    const Value_t commandValue = submit.Command->Get(binding);
    const Command_t *command   = commandValue.AsCommand();
    if (command == nullptr)
    {
        if (!commandValue.IsNull() && !_ReportedWrongType)
        {
            _ReportedWrongType = true;
            ReportUiError((Origin() + ": SubmitCommand is a " + ToString(commandValue.Type()) + ", not a command").c_str());
        }
        return;
    }

    const Value_t text(_Buffer);
    if (!command->CanExecute(text))
        return;

    // Emptied before the command runs (which is after the view was drawn): the command gets the text as its parameter.
    if (submit.Clear)
    {
        _Buffer.clear();
        WriteEditable(_Text, _Edited, binding, _Buffer);
    }
    context.Defer([command, text]() { command->Execute(text); });
}

} // namespace OverlayUi::Details
