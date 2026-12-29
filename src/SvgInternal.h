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

#include <OverlayUi/Svg.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The internals of the SVG support (Svg.h): the validated document, its canonical text, the shared state of a library and the backend (the only code
// that includes LunaSVG, SvgRaster.cpp).

namespace OverlayUi::Details
{

// An element of a validated document. Attribute values were checked against their grammar; `style` attributes and `<style>` contents are canonical.
struct SvgNode_t
{
    std::string Name;
    std::vector<std::pair<std::string, std::string>> Attributes; // In document order, without the namespace declarations.
    std::vector<SvgNode_t> Children;
    std::string Css; // `<style>` only: the canonical sheet.

    const std::string *Find(std::string_view attribute) const;
};

// What validation gives.
struct SvgDocument_t
{
    SvgNode_t Root;
    std::map<std::string, std::string, std::less<>> Ids; // id -> element name.
    size_t Elements = 0;
};

// Parses and validates `bytes` against the accepted subset and the limits (Svg.h). Never calls the backend. Nothing is thrown.
SvgResult_t ParseSvgDocument(std::string_view bytes, const SvgLimits_t &limits, SvgDocument_t &document);

// The canonical text of a validated document. `transforms`: id -> transform list to put before the element's own transform.
std::string SerializeSvg(const SvgNode_t &root, const std::map<std::string, std::string, std::less<>> &transforms = {});

// Number formatting independent of the locale ("%.9g" like, '.' as the decimal separator).
std::string FormatSvgNumber(double value);

// True for the elements a transform override applies to.
bool IsTransformableSvgElement(std::string_view name);

// A registered source. Immutable once registered.
struct SvgSource_t
{
    std::string Name;
    uint64_t Revision = 0; // Unique per registration in the library.
    size_t Bytes      = 0; // The registered bytes (what counts against the limits).
    SvgDocument_t Document;
    std::string Canonical; // SerializeSvg(Document.Root).
    float Width  = 0.0f;   // Intrinsic size (LunaSVG).
    float Height = 0.0f;
};

struct SvgLibraryCore_t
{
    explicit SvgLibraryCore_t(SvgLimits_t limits)
        : Limits(limits)
    {
    }

    SvgLimits_t Limits;
    std::map<std::string, std::shared_ptr<const SvgSource_t>, std::less<>> Sources;
    size_t TotalBytes     = 0;
    uint64_t NextRevision = 1;
    ImageStore_t *Images  = nullptr;

    // Raster accounting: any thread (the pixels may be released by the thread that drops the last image).
    std::atomic<uint64_t> RasterBytes{0};
    std::atomic<uint64_t> RasterCount{0};
    std::atomic<uint64_t> NextSerial{1};

    std::shared_ptr<const SvgSource_t> Find(std::string_view name) const;

    // Reserves `bytes` of raster budget; false when the budget would be exceeded.
    bool Admit(uint64_t bytes);
    void Release(uint64_t bytes);
};

// ----- Backend (SvgRaster.cpp) -----------------------------------------------------------------------------------------------------------

// Loads the canonical text and gives its intrinsic size. BackendFailed when LunaSVG refuses it or the size is not positive.
SvgResult_t SvgBackendMeasure(const std::string &canonical, float &width, float &height);

// Loads `canonical`, applies `overrideCss` after every rule of the document, renders the document scaled uniformly to fit `width` x `height` and centered,
// and writes straight (not premultiplied) RGBA rows without padding to `rgba` (width * height * 4 bytes).
SvgResult_t SvgBackendRender(const std::string &canonical, const std::string &overrideCss, uint32_t width, uint32_t height, uint8_t *rgba);

// How many documents the backend loaded since the start of the process. For the tests (a refused document never reaches the backend).
uint64_t SvgBackendLoadCount();

// Converts premultiplied ARGB32 (native endianness, as plutovg stores it) rows with `stride` bytes to straight RGBA without padding. Exposed for the tests.
void ConvertPremultipliedArgbToRgba(const uint8_t *argb, int stride, uint32_t width, uint32_t height, uint8_t *rgba);

} // namespace OverlayUi::Details
