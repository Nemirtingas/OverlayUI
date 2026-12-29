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

#include <OverlayUi/View.h>

#include <OverlayUi/UiQueue.h>
#include <OverlayUi/ViewLoader.h>

namespace OverlayUi
{

namespace
{

void SaveNamed(const Control_t &control, ViewState_t &state)
{
    if (!control.Name().empty())
    {
        ControlState_t saved;
        control.SaveState(saved);
        if (!saved.IsEmpty())
            state.emplace(control.Name(), std::move(saved));
    }

    for (const auto &child : control.Children())
        SaveNamed(*child, state);
}

void RestoreNamed(Control_t &control, const ViewState_t &state)
{
    if (!control.Name().empty())
    {
        const auto it = state.find(control.Name());
        if (it != state.end())
            control.RestoreState(it->second);
    }

    for (const auto &child : control.Children())
        RestoreNamed(*child, state);
}

// Runs one deferred action; the exceptions of the host's code (a command already catches its own) are reported, never propagated.
void RunAction(const DeferredActions_t::Action_t &action)
{
    try
    {
        action();
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
    }
}

} // namespace

// ----- DeferredActions_t, DrawContext_t::Defer -------------------------------------------------------------------------------------------

void DeferredActions_t::Add(Action_t action)
{
    if (action)
        _Actions.push_back(std::move(action));
}

void DeferredActions_t::Run()
{
    AssertInAnyUiQueue();

    // By index: an action may add another one (which runs in this same pass).
    for (size_t index = 0; index < _Actions.size(); ++index)
    {
        // Moved out first: the vector may grow (and move its elements) while the action runs.
        Action_t action = std::move(_Actions[index]);
        RunAction(action);
    }
    _Actions.clear();
}

void DrawContext_t::Defer(DeferredActions_t::Action_t action) const
{
    if (_Deferred != nullptr)
        _Deferred->Add(std::move(action));
    else if (action)
        RunAction(action);
}

// ----- View_t ----------------------------------------------------------------------------------------------------------------------------

View_t::View_t(std::string id, std::shared_ptr<const ControlDesc_t> description, std::unique_ptr<Control_t> root, std::vector<DocMember_t> viewProperties)
    : _Id(std::move(id))
    , _Description(std::move(description))
    , _Root(std::move(root))
    , _ViewProperties(std::move(viewProperties))
{
    _Root->_IsViewRoot = true;
}

View_t::~View_t()
{
    // The controls (and the host's ones) are destroyed in the queue, like they were created.
    AssertInAnyUiQueue();
}

const DocValue_t *View_t::FindViewProperty(std::string_view name) const
{
    for (const DocMember_t &member : _ViewProperties)
    {
        if (member.Key == name)
            return &member.Value;
    }
    return nullptr;
}

void View_t::SetGlobalStyles(std::shared_ptr<const StyleSheet_t> sheet)
{
    AssertInAnyUiQueue();

    _GlobalStyles = std::move(sheet);
}

void View_t::Draw(const Value_t &dataContext, const ViewModelRegistry_t *registry)
{
    AssertInAnyUiQueue();

    // The commands the controls defer run when the whole view has been drawn, in this same frame (Control.h, "Commands").
    DeferredActions_t deferred;
    BindingContext_t binding(dataContext, registry);
    const DrawContext_t context(std::move(binding), _Id, _GlobalStyles.get(), &deferred);
    _Root->Draw(context);
    deferred.Run();
}

ControlSnapshot_t View_t::Snapshot(const Value_t &dataContext, const ViewModelRegistry_t *registry) const
{
    AssertInAnyUiQueue();

    BindingContext_t binding(dataContext, registry);
    return _Root->Snapshot(binding);
}

bool View_t::IsVisible(const Value_t &dataContext, const ViewModelRegistry_t *registry) const
{
    AssertInAnyUiQueue();
    BindingContext_t binding(dataContext, registry);
    return _Root->IsVisible(binding);
}

Control_t *View_t::FindByName(std::string_view name) const
{
    return _Root->FindByName(name);
}

ViewState_t View_t::SaveState() const
{
    AssertInAnyUiQueue();

    ViewState_t state;
    SaveNamed(*_Root, state);
    return state;
}

void View_t::RestoreState(const ViewState_t &state)
{
    AssertInAnyUiQueue();

    RestoreNamed(*_Root, state);
}

} // namespace OverlayUi
