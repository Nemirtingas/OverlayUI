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

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

// Embedded views
// --------------
// The views that ship with an application are JSON files of its source tree, compiled into the binary. The CMake function
//
//     overlay_ui_embed_views(<target> [NAME <identifier>] [<file.json>...])      (cmake/OverlayUiEmbedViews.cmake)
//
// generates one C++ source that holds the bytes of the files and a table name -> content, and adds it to <target>. The name of a view is the name of
// its file without the extension ("views/Overlay.json" is "Overlay"). The generated source defines
//
//     OverlayUi::EmbeddedViews_t OverlayUi::GetEmbeddedViews_<NAME>();       // NAME is "Default" when not given
//
// which the application declares with OVERLAYUI_DECLARE_EMBEDDED_VIEWS(<NAME>) and calls. EmbeddedViews_t only reads the table: it does not depend on
// UiHost_t. Loading is a loop that the application (or ViewStore_t) writes:
//
//     OVERLAYUI_DECLARE_EMBEDDED_VIEWS(Default)
//     ...
//     for (const OverlayUi::EmbeddedView_t &view : OverlayUi::GetEmbeddedViews_Default().Views())
//         host.AddView(view.Name, view.Content);
//
// Everything here may be used from any thread: a table is immutable and has static storage duration, so the names and the contents it hands out stay
// valid for the life of the program.

namespace OverlayUi
{

// A name and a content, both views into the table (static storage).
struct EmbeddedView_t
{
    std::string_view Name;    // The file name without its extension.
    std::string_view Content; // The bytes of the file, as they were when the application was built (not NUL terminated).
};

// One row of the generated table. Plain data, constant-initialised: nothing runs at start-up, there is no initialisation order to care about.
struct EmbeddedViewData_t
{
    const char *Name;
    const unsigned char *Data;
    size_t Size;
};

class EmbeddedViews_t
{
  public:
    // No view.
    EmbeddedViews_t() = default;
    // `table` must have static storage duration (the generated source guarantees it) and `count` rows. A null table or a count of 0 is no view.
    EmbeddedViews_t(const EmbeddedViewData_t *table, size_t count) noexcept;

    size_t Count() const noexcept { return _Count; }
    bool Empty() const noexcept { return _Count == 0; }

    // The views, in the order the files were given to overlay_ui_embed_views (which is also the order in which an application adds them).
    std::vector<EmbeddedView_t> Views() const;
    std::vector<std::string_view> Names() const;

    // Names are case sensitive. Has() is false for an empty name.
    bool Has(std::string_view name) const noexcept;
    // The content of the view, or nothing when there is no such view. An empty file cannot be embedded, so a found content is never empty.
    std::optional<std::string_view> Find(std::string_view name) const noexcept;

  private:
    const EmbeddedViewData_t *_Table = nullptr;
    size_t _Count                    = 0;
};

} // namespace OverlayUi

// Declares the function that overlay_ui_embed_views generated for NAME, at global scope:
//     OVERLAYUI_DECLARE_EMBEDDED_VIEWS(Default)   ->   OverlayUi::GetEmbeddedViews_Default()
#define OVERLAYUI_DECLARE_EMBEDDED_VIEWS(Name) \
    namespace OverlayUi                        \
    {                                          \
    EmbeddedViews_t GetEmbeddedViews_##Name(); \
    }
