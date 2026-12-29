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

#include <OverlayUi/Document.h>
#include <optional>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace OverlayUi
{
class UiHost_t;

// Priority increases in declaration order.
enum class ViewLayer_e
{
    Embedded,
    Disk,
    Runtime,
};

struct ViewSource_t
{
    ViewLayer_e Layer;
    std::string Text; // Empty for AddView(id, DocValue_t), which has no source text.
    uint64_t Revision = 0;
};

struct SetViewResult_t
{
    bool Ok = false;
    std::vector<LoadError_t> Errors;
    std::string Message;
};

// The host and queue must outlive every call; callers must join before destroying them.
// All methods may be called from any thread. They serialize with the host's frame.
// SetView parses outside the queue, then compiles and creates controls under its execution lock.
// From within a queue, parsing is delegated to a temporary worker and the call waits for it.
// An invalid view leaves all layers and the displayed view unchanged. No method throws.
class ViewStore_t
{
  public:
    explicit ViewStore_t(UiHost_t &host) noexcept
        : _Host(host)
    {
    }
    // Replaces one layer. Ok is false and errors are returned if validation fails.
    SetViewResult_t SetView(std::string_view id, ViewLayer_e layer, std::string_view json) noexcept;
    // Removes one layer; false if absent, stopped, or the lower layer cannot be recreated.
    bool ClearView(std::string_view id, ViewLayer_e layer) noexcept;
    // A copy of the active layer and source, or empty if there is no active view.
    std::optional<ViewSource_t> GetViewSource(std::string_view id) const noexcept;
    std::optional<ViewSource_t> GetViewSource(std::string_view id, ViewLayer_e layer) const noexcept;

  private:
    UiHost_t &_Host;
};
} // namespace OverlayUi
