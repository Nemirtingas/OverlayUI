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

#include <OverlayUi/InGameOverlay/McpBinding.h>
#include <OverlayUi/Tools.h>
#include <OverlayUi/UiHost.h>
#include <OverlayUi/UiQueue.h>

namespace OverlayUi
{
struct McpBinding_t::Entry
{
    McpBinding_t *Binding;
    std::string Name;
};

McpBinding_t::McpBinding_t(InGameOverlay::RendererHook_t &hook, UiHost_t &host, UiQueue_t &queue, ToolRegistry_t &registry)
    : _Hook(hook)
    , _Host(host)
    , _Queue(queue)
    , _Registry(registry)
{
}

McpBinding_t::~McpBinding_t()
{
    for (const auto &entry : _Entries)
        _Hook.RemoveMcpTool(entry->Name.c_str());
    if (_Started)
        _Hook.StopMcpServer();
}

bool McpBinding_t::Register()
{
    if (!_Entries.empty())
        return false;
    _Entries.reserve(_Registry.Tools().size());
    for (const auto &tool : _Registry.Tools())
    {
        auto entry     = std::make_unique<Entry>();
        entry->Binding = this;
        entry->Name    = tool.Name;
        InGameOverlay::McpTool_t descriptor{tool.Name.c_str(), tool.Description.c_str(), tool.InputSchema.c_str(), &Call, entry.get()};
        if (!_Hook.AddMcpTool(descriptor))
        {
            for (const auto &registered : _Entries)
                _Hook.RemoveMcpTool(registered->Name.c_str());
            _Entries.clear();
            return false;
        }
        _Entries.push_back(std::move(entry));
    }
    return true;
}

void McpBinding_t::Call(const char *arguments, size_t size, InGameOverlay::McpToolResponse_t *response, void *parameter)
{
    auto &entry   = *static_cast<Entry *>(parameter);
    auto &binding = *entry.Binding;
    auto frame    = binding._Queue.EnterFrame();
    if (!binding._Queue.Dispatch(
            [&]
            {
                auto result = binding._Registry.Call(entry.Name, std::string_view(arguments, size));
                if (result.Ok)
                    response->SetText(result.Text.data(), result.Text.size());
                else
                    response->SetError(result.Text.data(), result.Text.size());
            }))
    {
        constexpr char error[] = "UI queue stopped";
        response->SetError(error, sizeof(error) - 1);
    }
}

InGameOverlay::McpServerCallbacks_t McpBinding_t::Callbacks()
{
    InGameOverlay::McpServerCallbacks_t callbacks;
    callbacks.UserParameter     = this;
    callbacks.IsOverlayVisible  = [](void *p) { return static_cast<McpBinding_t *>(p)->_Host.IsOpenRequested(); };
    callbacks.SetOverlayVisible = [](bool visible, void *p) { static_cast<McpBinding_t *>(p)->_Host.RequestOpen(visible); };
    return callbacks;
}

bool McpBinding_t::Start(const std::string &name)
{
    if (_Started)
        return false;
    return _Started = _Hook.StartMcpServer(name, Callbacks());
}
bool McpBinding_t::StartWithTransport(InGameOverlay::McpServerTransport_t transport)
{
    if (_Started)
        return false;
    return _Started = _Hook.StartMcpServerWithTransport(transport, Callbacks());
}
bool McpBinding_t::PushMessage(const char *message, size_t size)
{
    return _Started && _Hook.PushMcpMessage(message, size);
}
} // namespace OverlayUi
