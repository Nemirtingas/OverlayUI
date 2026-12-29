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
#include <OverlayUi/ViewStore.h>
#include <OverlayUi/UiHost.h>
#include <future>
#include <utility>

namespace OverlayUi
{
SetViewResult_t ViewStore_t::SetView(std::string_view id, ViewLayer_e layer, std::string_view json) noexcept
{
    try
    {
        if (id.empty() || static_cast<unsigned>(layer) > 2)
            return {false, {}, "invalid view id or layer"};
        // A command can call us while it owns the queue. Parse on a separate
        // thread in that case, so even this path never parses under the lock.
        DocumentResult_t parsed;
        if (IsInAnyUiQueue())
        {
            auto task = std::async(std::launch::async, [&]() { return ParseJsonDocument(json, _Host._Options.Limits); });
            parsed    = task.get();
        }
        else
            parsed = ParseJsonDocument(json, _Host._Options.Limits);
        if (!parsed.Ok)
        {
            _Host._Diagnostics.Record(DiagnosticKind_e::Load, std::string(id), parsed.Error.Pointer, parsed.Error.Message);
            return {false, {std::move(parsed.Error)}, {}};
        }
        auto scope = _Host._Queue.EnterFrame();
        if (_Host._Queue.IsStopped())
            return {false, {}, "UI queue stopped"};
        AddViewResult_t result = _Host._SetDocument(id, layer, json, parsed.Document);
        if (!result.Ok())
        {
            for (const auto &error : result.Errors)
                _Host._Diagnostics.Record(DiagnosticKind_e::Load, std::string(id), error.Pointer, error.Message);
            if (result.Errors.empty() && !result.Message.empty())
                _Host._Diagnostics.Record(DiagnosticKind_e::Load, std::string(id), {}, result.Message);
        }
        return {result.Ok(), std::move(result.Errors), std::move(result.Message)};
    }
    catch (...)
    {
        return {false, {}, "view replacement failed"};
    }
}

bool ViewStore_t::ClearView(std::string_view id, ViewLayer_e layer) noexcept
{
    try
    {
        auto scope = _Host._Queue.EnterFrame();
        return !_Host._Queue.IsStopped() && _Host._ClearLayer(id, layer);
    }
    catch (...)
    {
        return false;
    }
}

std::optional<ViewSource_t> ViewStore_t::GetViewSource(std::string_view id) const noexcept
{
    try
    {
        auto scope = _Host._Queue.EnterFrame();
        if (_Host._Queue.IsStopped())
            return {};
        return _Host._Source(id);
    }
    catch (...)
    {
        return {};
    }
}

std::optional<ViewSource_t> ViewStore_t::GetViewSource(std::string_view id, ViewLayer_e layer) const noexcept
{
    try
    {
        auto scope       = _Host._Queue.EnterFrame();
        const auto index = static_cast<size_t>(layer);
        auto it          = _Host._Layers.find(id);
        if (_Host._Queue.IsStopped() || index >= 3 || it == _Host._Layers.end() || !it->second[index])
            return {};
        return ViewSource_t{layer, it->second[index]->Source, it->second[index]->Revision};
    }
    catch (...)
    {
        return {};
    }
}
} // namespace OverlayUi
