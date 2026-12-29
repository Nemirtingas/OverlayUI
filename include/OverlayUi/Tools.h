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

#include <functional>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace OverlayUi
{
class UiHost_t;

struct ToolResult_t
{
    bool Ok = false;
    std::string Text;
};

struct Tool_t
{
    std::string Name;
    std::string Description;
    std::string InputSchema;
    std::function<ToolResult_t(std::string_view)> Function;
};

// The registry and its callbacks are used on the UI queue; the host must outlive them.
class ToolRegistry_t
{
  public:
    bool Add(std::string name, std::string description, std::string schema, std::function<ToolResult_t(std::string_view)> function) noexcept;
    const std::vector<Tool_t> &Tools() const noexcept { return _Tools; }
    ToolResult_t Call(std::string_view name, std::string_view arguments) const noexcept;

  private:
    std::vector<Tool_t> _Tools;
};

struct UiToolsOptions_t
{
    // Save is asynchronous: call ui_save_view again with the same id to
    // retrieve its completion or I/O error. The host outlives the registry.
    bool AllowWrite = false;
    bool AllowSave  = false;
    // Where the saves go (UTF-8), usually the folder a DiskViewSource_t of the host reads. ui_get_paths reports it, with what the host does with it:
    // OverrideLoaded when a DiskViewSource_t reads it, OverrideHotReload when that source also follows its changes (hotReload = true).
    std::string OverrideDirectory;
    bool OverrideLoaded     = false;
    bool OverrideHotReload  = false;
    size_t MaxResponseBytes = 65536;
    size_t MaxPageSize      = 100;
};

bool RegisterUiTools(UiHost_t &host, ToolRegistry_t &registry, UiToolsOptions_t options = {}) noexcept;
} // namespace OverlayUi
