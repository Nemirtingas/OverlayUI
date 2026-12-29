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

#pragma once

#include <InGameOverlay/RendererHook.h>
#include <memory>
#include <string>
#include <vector>

namespace OverlayUi
{
class UiHost_t;
class UiQueue_t;
class ToolRegistry_t;

// The hook, registry, host and queue must outlive this binding. Destroy it
// outside the queue, before releasing the hook or destroying the registry.
class McpBinding_t
{
  public:
    McpBinding_t(InGameOverlay::RendererHook_t &hook, UiHost_t &host, UiQueue_t &queue, ToolRegistry_t &registry);
    ~McpBinding_t();
    McpBinding_t(const McpBinding_t &)            = delete;
    McpBinding_t &operator=(const McpBinding_t &) = delete;
    bool Register();
    bool Start(const std::string &name);
    bool StartWithTransport(InGameOverlay::McpServerTransport_t transport);
    bool PushMessage(const char *message, size_t size);

  private:
    struct Entry;
    static void Call(const char *, size_t, InGameOverlay::McpToolResponse_t *, void *);
    InGameOverlay::McpServerCallbacks_t Callbacks();
    InGameOverlay::RendererHook_t &_Hook;
    UiHost_t &_Host;
    UiQueue_t &_Queue;
    ToolRegistry_t &_Registry;
    std::vector<std::unique_ptr<Entry>> _Entries;
    bool _Started = false;
};
} // namespace OverlayUi
