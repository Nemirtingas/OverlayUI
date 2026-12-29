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

#include <OverlayUi/ImGui.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// SVG artwork for the views
// -------------------------
// The host registers SVG documents under a name (SvgLibrary_t::Register: the bytes are copied, the library never reads a file or the network), and a
// view shows one with the `Svg` control (`"Source": "machine"`), whose `SvgElement` children bind the fill, the stroke, the visibility and a transform of
// the elements of the document that have an `id`. The document is rasterized with LunaSVG at the size of the control in physical pixels, and shown
// through the ImageStore_t of the host (UiHostOptions_t::Images).
//
// What a document may contain (anything else is refused by Register, with a message)
// ---------------------------------------------------------------------------------------
//  - XML: UTF-8, an optional `<?xml?>` declaration, comments, the five predefined entities and character references. No DOCTYPE (so no entity
//    declaration), no processing instruction, CDATA only inside `<style>`.
//  - Elements: `svg` (the root only), `g`, `defs`, `path`, `rect`, `circle`, `ellipse`, `line`, `polyline`, `polygon`, `linearGradient`, `radialGradient`,
//    `stop`, `clipPath`, `style`, `title`, `desc` (the last two are ignored). No text, image, use, symbol, marker, pattern, mask, filter, script,
//    animation or foreign content.
//  - Attributes: the geometry of each element, `id`, `class`, `style`, `transform`, `viewBox`, `preserveAspectRatio`, the namespaces of SVG and XLink,
//    `href` / `xlink:href` to a local fragment (`#id`, gradients only), and the presentation properties below. Every value is checked against its grammar.
//  - Presentation properties (attributes, inline `style`, `<style>` sheets): fill, fill-opacity, fill-rule, stroke, stroke-width, stroke-opacity,
//    stroke-linecap, stroke-linejoin, stroke-miterlimit, opacity, display, visibility, clip-path, clip-rule, color, stop-color, stop-opacity (no dashes).
//    Every number is within +-1e6; an element has at most 64 attributes. A paint is `none`, `currentColor`, a color or `url(#id)` (optionally followed by a fallback color).
//  - Style sheets: rules of selectors made of a type or `*`, `#id` and `.class`, joined by descendant (space) or child (`>`) combinators, in lists
//    separated by commas; declarations of the properties above with an optional `!important` (not in a `style` attribute). No at-rule, no escape, no pseudo-class, no attribute
//    selector.
//  - Ids: not empty, unique, `[A-Za-z_][A-Za-z0-9_-]*`.
// The document is re-serialized from what was validated: LunaSVG only ever sees that canonical text.
//
// Element overrides (SvgElementOverride_t, the `SvgElement` control)
// -----------------------------------------------------------------
//  - Fill, Stroke: a color in the syntax of OverlayUI (TryParseColor: "#rrggbbaa", "rgba(...)"...). It replaces the paint of the element and its
//    opacity (fill-opacity, stroke-opacity) with the alpha of the color, before any rule of the document, `!important` ones included. The descendants
//    inherit it like any SVG property, unless they have their own.
//  - Hidden: the element and its descendants are not drawn (`display: none`). Not hidden keeps the visibility of the document (a hidden ancestor
//    stays hidden).
//  - Transform: translate (user units), scale and rotation (degrees) in the coordinates of the parent of the element, around its origin, applied after
//    the element's own transform: M = Translate * Rotate * Scale * M_element (column vectors). Every component must be finite and within +-1e6,
//    otherwise the whole transform is ignored.
// Removing an override gives the document back exactly: every raster is made from the registered source, nothing accumulates.
//
// Limits (SvgLimits_t, defaults): 1 MiB per source, 64 sources and 8 MiB of sources per library, 4096 elements and 64 levels of nesting per source,
// rasters of at most 2048 pixels per axis and 4194304 pixels, and 64 MiB of rasters for the library. A raster counts 8 bytes per pixel (the RGBA pixels
// and the texture made from them) from its rasterization until its pixels are released, which happens after the image that shows it was deleted by the
// frame of the ImageStore_t: replaced or destroyed rasters keep counting until then. The memory LunaSVG uses while it renders (its bitmap, the layers
// of groups with an opacity or a clip) is transient and not counted.
//
// Threads: UI queue, except the release of raster pixels (any thread).

namespace OverlayUi
{

class ImageStore_t;

struct SvgLimits_t
{
    size_t MaxSourceBytes      = 1024 * 1024;
    size_t MaxSources          = 64;
    size_t MaxTotalSourceBytes = 8 * 1024 * 1024;
    size_t MaxElements         = 4096;
    size_t MaxDepth            = 64;
    uint32_t MaxRasterAxis     = 2048;
    uint64_t MaxRasterPixels   = 4194304;
    uint64_t MaxRasterBytes    = 64 * 1024 * 1024; // Every raster of the library, 8 bytes per pixel.
};

enum class SvgStatus_e
{
    Ok,
    InvalidName,   // Register: an empty name.
    LimitExceeded, // A limit of SvgLimits_t (bytes, sources, elements, nesting, raster size or budget).
    Malformed,     // Not well formed XML or CSS, or a value that does not follow its grammar.
    Unsupported,   // An element, attribute, property, selector or construct outside the accepted subset.
    DuplicateId,   // Two elements with the same id.
    NotFound,      // No source of that name.
    BackendFailed, // LunaSVG refused the document or failed to rasterize.
};

struct SvgResult_t
{
    SvgStatus_e Status = SvgStatus_e::Ok;
    std::string Message; // Empty when Ok; otherwise what is wrong and, for a document, where (line and column).

    bool Ok() const { return Status == SvgStatus_e::Ok; }
};

namespace Details
{

// Opaque, implemented by the library.
struct SvgLibraryCore_t;
struct SvgSource_t;

} // namespace Details

// The named SVG sources of a host (UiHost_t::Svgs()), or of an application that rasterizes with SvgInstance_t itself. UI queue.
class SvgLibrary_t
{
  public:
    explicit SvgLibrary_t(SvgLimits_t limits = {});
    ~SvgLibrary_t();

    SvgLibrary_t(const SvgLibrary_t &)            = delete;
    SvgLibrary_t &operator=(const SvgLibrary_t &) = delete;

    // Validates `bytes` (the subset above, the limits), copies them and makes them the source `name`. All or nothing: on failure the previous source of
    // that name, if any, stays. A replacement is seen by the instances at their next rasterization.
    SvgResult_t Register(std::string_view name, std::string_view bytes);
    // Removes a source. False when there is none. The instances that use it show nothing from their next rasterization (NotFound).
    bool Unregister(std::string_view name);

    bool Contains(std::string_view name) const;
    std::vector<std::string> Names() const;
    size_t SourceCount() const;
    size_t SourceBytes() const;

    // The intrinsic size of a source (its width and height in user units, from its width/height or viewBox); empty when there is no such source.
    std::optional<ImVec2> IntrinsicSize(std::string_view name) const;

    // The store that makes the textures of the `Svg` control. Borrowed: it must outlive its use. Null: the control draws an empty space.
    void SetImageStore(ImageStore_t *store);
    ImageStore_t *ImageStore() const;

    const SvgLimits_t &Limits() const;
    // The bytes of rasters counted against SvgLimits_t::MaxRasterBytes now (current and retired, until their pixels are released). Any thread.
    uint64_t RasterBytes() const;
    // How many rasterizations the library made. For the tests.
    uint64_t RasterCount() const;

    // For the controls of the library.
    const std::shared_ptr<Details::SvgLibraryCore_t> &Core() const { return _Core; }

  private:
    std::shared_ptr<Details::SvgLibraryCore_t> _Core;
};

// The transform of an element override. The defaults change nothing.
struct SvgTransform_t
{
    double TranslateX = 0.0;
    double TranslateY = 0.0;
    double ScaleX     = 1.0;
    double ScaleY     = 1.0;
    double Rotate     = 0.0; // Degrees.

    bool operator==(const SvgTransform_t &other) const;
    bool operator!=(const SvgTransform_t &other) const { return !(*this == other); }
};

// What an instance changes on one element. Empty fields change nothing.
struct SvgElementOverride_t
{
    std::string Fill;   // A color for TryParseColor; empty: the paint of the document.
    std::string Stroke; // Same.
    bool Hidden = false;
    std::optional<SvgTransform_t> Transform;

    bool operator==(const SvgElementOverride_t &other) const;
    bool operator!=(const SvgElementOverride_t &other) const { return !(*this == other); }
};

// Pixels of a raster: `Width` x `Height` RGBA, 4 bytes per pixel, rows without padding, not premultiplied (what ImageStore_t expects). Shared: the
// pixels stay counted against the budget of the library until the last owner releases them.
struct SvgRaster_t
{
    uint32_t Width  = 0;
    uint32_t Height = 0;
    std::shared_ptr<const std::vector<uint8_t>> Pixels;
    uint64_t Serial = 0; // Unique per rasterization of the library: a new raster has a new serial.

    bool IsEmpty() const { return Pixels == nullptr; }
};

struct SvgRasterResult_t
{
    SvgResult_t Result;                // Not Ok: Raster is empty.
    SvgRaster_t Raster;                // The current raster of the instance.
    std::vector<std::string> Warnings; // Overrides that were ignored (unknown id, invalid color, non-finite transform...), one message each.
    bool Rasterized = false;           // False when the previous raster was reused (nothing changed).
};

// One use of a source with its own overrides: two instances of the same source never see each other's overrides. Keeps at most one raster (the
// current one). UI queue.
class SvgInstance_t
{
  public:
    SvgInstance_t(std::shared_ptr<Details::SvgLibraryCore_t> library, std::string source);
    ~SvgInstance_t();

    SvgInstance_t(const SvgInstance_t &)            = delete;
    SvgInstance_t &operator=(const SvgInstance_t &) = delete;

    const std::string &Source() const { return _SourceName; }
    void SetSource(std::string source);

    // Replaces every override (element id -> override). Nothing is rasterized here.
    void SetOverrides(std::map<std::string, SvgElementOverride_t> overrides);
    const std::map<std::string, SvgElementOverride_t> &Overrides() const { return _Overrides; }

    // The raster of `width` x `height` physical pixels: the document (its viewBox) scaled uniformly to fit and centered. Reuses the current raster when
    // the source, the overrides and the size did not change. On failure the current raster is dropped (no stale image).
    SvgRasterResult_t Rasterize(uint32_t width, uint32_t height);

    // Drops the current raster (it stays counted until its last owner releases it).
    void Reset();

    const SvgRaster_t &Current() const { return _Current; }

  private:
    std::shared_ptr<Details::SvgLibraryCore_t> _Library;
    std::string _SourceName;
    std::map<std::string, SvgElementOverride_t> _Overrides;
    uint64_t _OverridesVersion = 1;

    SvgRaster_t _Current;
    std::shared_ptr<const Details::SvgSource_t> _CurrentSource;
    uint64_t _CurrentOverridesVersion = 0;
    std::vector<std::string> _CurrentWarnings;
};

} // namespace OverlayUi
