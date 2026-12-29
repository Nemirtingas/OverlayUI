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

#include <OverlayUi/Control.h>

#include <OverlayUi/ControlRegistry.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/ViewLoader.h>

#include "ImGuiInternal.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <optional>

namespace OverlayUi
{

namespace
{

const std::string &EmptyString()
{
    static const std::string empty;
    return empty;
}

// Restores the ImGui stacks after an exception escaped from the drawing code of a control, without asserting (the error is reported by the caller).
void RecoverImGui(const ImGuiErrorRecoveryState &state)
{
    ImGuiIO &io               = ImGui::GetIO();
    const bool assertEnabled  = io.ConfigErrorRecoveryEnableAssert;
    const bool logEnabled     = io.ConfigErrorRecoveryEnableDebugLog;
    const bool tooltipEnabled = io.ConfigErrorRecoveryEnableTooltip;

    io.ConfigErrorRecoveryEnableAssert   = false;
    io.ConfigErrorRecoveryEnableDebugLog = false;
    io.ConfigErrorRecoveryEnableTooltip  = false;
    ImGui::ErrorRecoveryTryToRecoverState(&state);
    io.ConfigErrorRecoveryEnableAssert   = assertEnabled;
    io.ConfigErrorRecoveryEnableDebugLog = logEnabled;
    io.ConfigErrorRecoveryEnableTooltip  = tooltipEnabled;
}

} // namespace

// ----- ControlState_t ------------------------------------------------------------------------------------------------------------------

void ControlState_t::Set(std::string key, Value_t value)
{
    for (auto &entry : _Entries)
    {
        if (entry.first == key)
        {
            entry.second = std::move(value);
            return;
        }
    }
    _Entries.emplace_back(std::move(key), std::move(value));
}

const Value_t *ControlState_t::Find(std::string_view key) const
{
    for (const auto &entry : _Entries)
    {
        if (entry.first == key)
            return &entry.second;
    }
    return nullptr;
}

// ----- Control_t -------------------------------------------------------------------------------------------------------------------------

Control_t::Control_t()
{
    static std::atomic<unsigned long long> next{0};
    _InstanceId = std::to_string(next.fetch_add(1, std::memory_order_relaxed));
}

Control_t::~Control_t() = default;

const ControlType_t *Control_t::Type() const
{
    return _Desc == nullptr ? nullptr : &_Desc->Type();
}

const std::string &Control_t::TypeName() const
{
    return _Desc == nullptr ? EmptyString() : _Desc->Type().Name();
}

const std::string &Control_t::Name() const
{
    return _Desc == nullptr ? EmptyString() : _Desc->Name();
}

const std::string &Control_t::StyleClass() const
{
    return _Desc == nullptr ? EmptyString() : _Desc->StyleClass();
}

const std::string &Control_t::Origin() const
{
    return _Desc == nullptr ? EmptyString() : _Desc->Origin();
}

void Control_t::ForEachChild(const BindingContext_t &ownContext, const ChildVisitor_t &visitor) const
{
    for (const auto &child : _Children)
        visitor(*child, ownContext);
}

Control_t *Control_t::FindByName(std::string_view name)
{
    if (!name.empty() && Name() == name)
        return this;

    for (const auto &child : _Children)
    {
        if (Control_t *found = child->FindByName(name))
            return found;
    }
    return nullptr;
}

BindingContext_t Control_t::ContextFor(const BindingContext_t &parentContext) const
{
    const bool hasDataContext = _DataContext.IsBound() || !_DataContext.Literal().IsNull();
    if (!hasDataContext)
        return parentContext;

    BindingContext_t context = parentContext.WithSelf(_DataContext.Get(parentContext));
    if (_IsViewRoot)
    {
        // The data context of the root is the root of the view.
        context.Root   = context.Self;
        context.Parent = Value_t();
    }
    return context;
}

void Control_t::SetLastRect(const Rect_t &rect)
{
    _LastRect = rect;
    _RectSet  = true;
}

BoundSetStatus_e Control_t::WriteVisible(const DrawContext_t &context, bool visible)
{
    if (_Visible.IsBound())
        return _Visible.Set(context.Binding(), visible);

    if (_Visible.Literal() != visible)
    {
        _Visible              = Bound_t<bool>(visible);
        _VisibleChangedByUser = true;
    }
    return BoundSetStatus_e::Ok;
}

void Control_t::Adopt(Control_t &instance)
{
    instance._Parent = this;
    instance._Slot   = kNoSlot;
    instance._Index  = 0;
}

void Control_t::_AddChild(std::unique_ptr<Control_t> child, size_t slot)
{
    child->_Parent = this;
    child->_Slot   = slot;
    child->_Index  = _Children.size();
    _Children.push_back(std::move(child));
}

void Control_t::_ReportDrawFailure()
{
    std::string message = Origin().empty() ? std::string("(control)") : Origin();
    message += " (";
    message += TypeName();
    message += "): drawing failed: ";
    try
    {
        throw;
    }
    catch (const std::exception &e)
    {
        message += e.what();
    }
    catch (...)
    {
        message += "unknown exception";
    }
    ReportUiError(message.c_str());
}

bool Control_t::Draw(const DrawContext_t &parentContext)
{
    const bool hasDataContext = _DataContext.IsBound() || !_DataContext.Literal().IsNull();

    // Most controls keep the context of their parent: no copy then.
    std::optional<DrawContext_t> replaced;
    if (hasDataContext)
        replaced.emplace(parentContext.WithBinding(ContextFor(parentContext.Binding())));
    const DrawContext_t &ownContext = replaced ? *replaced : parentContext;

    if (!_Visible.Get(ownContext.Binding()))
    {
        _LastRect  = Rect_t();
        _LastFrame = -1;
        return false;
    }

    // Resolved before anything is pushed: if it throws (memory), the ImGui stacks are untouched.
    const Style_t *effective = _Desc != nullptr ? _Desc->EffectiveStyle(ownContext.GlobalStyles()) : nullptr;

    const std::string &name = Name();
    if (!name.empty())
        ImGui::PushID(name.data(), name.data() + name.size());
    else
        ImGui::PushID(_InstanceId.c_str());

    // The style of the control, popped by the scope whichever way this function is left. It is pushed before the state of the stacks is stored, so that
    // the recovery after an exception of OnDraw goes back to "style pushed" and the scope then pops exactly what it pushed.
    StyleScope_t style;
    if (effective != nullptr)
        style.Push(*effective);

    const float opacity = (std::clamp)(_Opacity.Get(ownContext.Binding()), 0.0f, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * opacity);

    ImGuiErrorRecoveryState recovery;
    ImGui::ErrorRecoveryStoreState(&recovery);

    _RectSet  = false;
    _OwnStyle = effective != nullptr ? &style : nullptr;
    try
    {
        OnDraw(ownContext);
        _DrawFailed = false;
    }
    catch (...)
    {
        RecoverImGui(recovery);
        if (!_DrawFailed)
            _ReportDrawFailure();
        _DrawFailed = true;
    }

    _OwnStyle = nullptr;

    if (!_RectSet)
        _LastRect = Rect_t{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
    _LastFrame = ImGui::GetFrameCount();

    ImGui::PopStyleVar();
    style.Pop();
    ImGui::PopID();
    return true;
}

ControlSnapshot_t Control_t::Snapshot(const BindingContext_t &parentContext) const
{
    const BindingContext_t context = ContextFor(parentContext);

    ControlSnapshot_t snapshot;
    snapshot.Type           = TypeName();
    snapshot.Name           = Name();
    snapshot.Class          = StyleClass();
    snapshot.Origin         = Origin();
    snapshot.Visible        = _Visible.Get(context);
    snapshot.LastDrawnFrame = _LastFrame;
    snapshot.LastRect       = _LastRect;

    if (const ControlType_t *type = Type())
    {
        for (const auto &property : type->Properties())
        {
            if (property->Kind() != PropertyKind_e::Value || property->Accessor() == nullptr)
                continue;

            // DataContext is read in the context of the parent (it is what replaces it); every other property in the control's own context.
            const bool isDataContext = property->Name() == "DataContext";
            PropertySnapshot_t value = property->Accessor()->Snapshot(*this, isDataContext ? parentContext : context);
            value.Name               = property->Name();
            snapshot.Properties.push_back(std::move(value));
        }

        // The free properties come after the declared ones, in document order.
        if (const Details::FreePropertiesAccessor_t *freeAccessor = type->FreeAccessor())
        {
            for (const FreeProperties_t::Entry_t &entry : freeAccessor->Get(*this).Entries())
            {
                PropertySnapshot_t value;
                value.Name    = entry.Name;
                value.Value   = entry.Value.Get(context);
                value.IsBound = entry.Value.IsBound();
                if (value.IsBound)
                    value.Binding = entry.Value.Binding()->Describe();
                value.Status = entry.Value.LastStatus();
                snapshot.Properties.push_back(std::move(value));
            }
        }
    }

    ForEachChild(context, [&snapshot](const Control_t &child, const BindingContext_t &childParentContext) { snapshot.Children.push_back(child.Snapshot(childParentContext)); });
    return snapshot;
}

void Control_t::SaveState(ControlState_t &state) const
{
    if (_VisibleChangedByUser && !_Visible.IsBound())
        state.Set("Visible", Value_t(_Visible.Literal()));
}

void Control_t::RestoreState(const ControlState_t &state)
{
    const Value_t *visible = state.Find("Visible");
    if (visible != nullptr && !_Visible.IsBound() && visible->TryAsBool())
    {
        _Visible              = Bound_t<bool>(*visible->TryAsBool());
        _VisibleChangedByUser = true;
    }
}

} // namespace OverlayUi
