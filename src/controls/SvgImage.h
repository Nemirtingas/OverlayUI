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

#include <OverlayUi/ControlRegistry.h>
#include <OverlayUi/ImageStore.h>
#include <OverlayUi/Svg.h>

#include <map>
#include <memory>
#include <string>

// What the controls that draw an SVG share (`Svg`, the `Icon` of a `Button`): the reference to a source of the host and its image. Implemented in
// Svg.cpp.

namespace OverlayUi::Details
{

struct SvgLibraryCore_t;

// What an SVG property of a control names: a source of the SvgLibrary_t of the host, looked up at every frame (it may be registered or replaced later).
class SvgSourceRef_t
{
  public:
    SvgSourceRef_t(std::string name, std::shared_ptr<SvgLibraryCore_t> library)
        : _Name(std::move(name))
        , _Library(std::move(library))
    {
    }

    const std::string &Name() const { return _Name; }
    const std::shared_ptr<SvgLibraryCore_t> &Library() const { return _Library; }

  private:
    std::string _Name;
    std::shared_ptr<SvgLibraryCore_t> _Library;
};

// The resolver of such a property (ControlTypeBuilder_t::Reference): fails the load when the host has no SVG library or the name is empty.
std::shared_ptr<const SvgSourceRef_t> ResolveSvgSource(const std::string &name, const LoadContext_t &context);

// The intrinsic size of the source (0 x 0 while it is not registered).
void SvgIntrinsicSize(const SvgSourceRef_t &source, float &width, float &height);

// One use of an SVG source drawn as an image: rasterized at the framebuffer scale, made into an image of the ImageStore_t of the host only when the
// raster changes. The previous image stays on screen until the renderer has loaded the new one (ImageSlot_t): no empty frame on a change. UI queue.
class SvgImage_t
{
  public:
    // The image of `source` at `width` x `height` logical pixels with `overrides`. What went wrong is appended to `problems`, one line each: a
    // missing source, a refused size or an exhausted budget gives an invalid image (never the previous one).
    ImageRef_t Update(const SvgSourceRef_t &source, std::map<std::string, SvgElementOverride_t> overrides, float width, float height, std::string &problems);

  private:
    std::unique_ptr<SvgInstance_t> _Instance;
    ImageSlot_t _Image; // The image of the current raster, and the previous one while the new texture loads.
    uint64_t _ImageSerial     = 0;
    ImageStore_t *_ImageStore = nullptr;
};

// Reports the problems of a control once, until they change; nothing while they stay the same, again after a frame without problem. Through
// ReportUiError and the journal of the host (ui_diagnostics) at the pointer `origin`, like a binding error.
class ProblemReport_t
{
  public:
    void Report(const std::string &origin, const std::string &problems);

  private:
    std::string _Reported;
};

} // namespace OverlayUi::Details
