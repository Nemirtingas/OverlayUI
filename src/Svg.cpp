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

#include "SvgInternal.h"

#include <OverlayUi/Style.h>
#include <OverlayUi/UiQueue.h>

#include <cmath>
#include <new>

namespace OverlayUi
{

namespace Details
{

std::shared_ptr<const SvgSource_t> SvgLibraryCore_t::Find(std::string_view name) const
{
    const auto found = Sources.find(name);
    return found == Sources.end() ? nullptr : found->second;
}

bool SvgLibraryCore_t::Admit(uint64_t bytes)
{
    uint64_t current = RasterBytes.load(std::memory_order_relaxed);
    for (;;)
    {
        if (bytes > Limits.MaxRasterBytes || current > Limits.MaxRasterBytes - bytes)
            return false;
        if (RasterBytes.compare_exchange_weak(current, current + bytes, std::memory_order_acq_rel, std::memory_order_relaxed))
            return true;
    }
}

void SvgLibraryCore_t::Release(uint64_t bytes)
{
    RasterBytes.fetch_sub(bytes, std::memory_order_acq_rel);
}

} // namespace Details

namespace
{

std::string HexColor(const ImVec4 &color)
{
    static const char digits[] = "0123456789abcdef";
    std::string out            = "#";
    for (float channel : {color.x, color.y, color.z})
    {
        const float clamped = channel < 0.0f ? 0.0f : (channel > 1.0f ? 1.0f : channel);
        const int value     = static_cast<int>(std::lround(clamped * 255.0f));
        out += digits[value >> 4];
        out += digits[value & 15];
    }
    return out;
}

float ClampAlpha(float alpha)
{
    return alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
}

} // namespace

// ----- SvgLibrary_t ------------------------------------------------------------------------------------------------------------------------

SvgLibrary_t::SvgLibrary_t(SvgLimits_t limits)
    : _Core(std::make_shared<Details::SvgLibraryCore_t>(limits))
{
}

SvgLibrary_t::~SvgLibrary_t() = default;

SvgResult_t SvgLibrary_t::Register(std::string_view name, std::string_view bytes)
{
    AssertInAnyUiQueue();
    Details::SvgLibraryCore_t &core = *_Core;
    if (name.empty())
        return {SvgStatus_e::InvalidName, "an SVG source needs a name"};
    const std::string label = "SVG source '" + std::string(name) + "': ";
    if (bytes.size() > core.Limits.MaxSourceBytes)
        return {SvgStatus_e::LimitExceeded, label + std::to_string(bytes.size()) + " bytes, more than the limit of " + std::to_string(core.Limits.MaxSourceBytes)};
    const std::shared_ptr<const Details::SvgSource_t> previous = core.Find(name);
    if (previous == nullptr && core.Sources.size() >= core.Limits.MaxSources)
        return {SvgStatus_e::LimitExceeded, label + "too many sources (limit " + std::to_string(core.Limits.MaxSources) + ")"};
    const size_t total = core.TotalBytes - (previous ? previous->Bytes : 0) + bytes.size();
    if (total > core.Limits.MaxTotalSourceBytes)
        return {
            SvgStatus_e::LimitExceeded,
            label + "the sources would take " + std::to_string(total) + " bytes, more than the limit of " + std::to_string(core.Limits.MaxTotalSourceBytes)};

    try
    {
        auto source        = std::make_shared<Details::SvgSource_t>();
        source->Name       = std::string(name);
        source->Bytes      = bytes.size();
        SvgResult_t result = Details::ParseSvgDocument(bytes, core.Limits, source->Document);
        if (!result.Ok())
            return {result.Status, label + result.Message};
        source->Canonical = Details::SerializeSvg(source->Document.Root);
        // The backend only sees the document now that it is validated.
        result = Details::SvgBackendMeasure(source->Canonical, source->Width, source->Height);
        if (!result.Ok())
            return {result.Status, label + result.Message};

        source->Revision                = core.NextRevision++;
        core.Sources[std::string(name)] = std::move(source);
        core.TotalBytes                 = total;
        return {};
    }
    catch (const std::exception &e)
    {
        return {SvgStatus_e::LimitExceeded, label + "out of memory: " + e.what()};
    }
}

bool SvgLibrary_t::Unregister(std::string_view name)
{
    AssertInAnyUiQueue();
    const auto found = _Core->Sources.find(name);
    if (found == _Core->Sources.end())
        return false;
    _Core->TotalBytes -= found->second->Bytes;
    _Core->Sources.erase(found);
    return true;
}

bool SvgLibrary_t::Contains(std::string_view name) const
{
    return _Core->Find(name) != nullptr;
}

std::vector<std::string> SvgLibrary_t::Names() const
{
    std::vector<std::string> names;
    for (const auto &entry : _Core->Sources)
        names.push_back(entry.first);
    return names;
}

size_t SvgLibrary_t::SourceCount() const
{
    return _Core->Sources.size();
}
size_t SvgLibrary_t::SourceBytes() const
{
    return _Core->TotalBytes;
}

std::optional<ImVec2> SvgLibrary_t::IntrinsicSize(std::string_view name) const
{
    const std::shared_ptr<const Details::SvgSource_t> source = _Core->Find(name);
    if (source == nullptr)
        return std::nullopt;
    return ImVec2(source->Width, source->Height);
}

void SvgLibrary_t::SetImageStore(OverlayUi::ImageStore_t *store)
{
    _Core->Images = store;
}
ImageStore_t *SvgLibrary_t::ImageStore() const
{
    return _Core->Images;
}
const SvgLimits_t &SvgLibrary_t::Limits() const
{
    return _Core->Limits;
}
uint64_t SvgLibrary_t::RasterBytes() const
{
    return _Core->RasterBytes.load(std::memory_order_acquire);
}
uint64_t SvgLibrary_t::RasterCount() const
{
    return _Core->RasterCount.load(std::memory_order_acquire);
}

// ----- Overrides ---------------------------------------------------------------------------------------------------------------------------

bool SvgTransform_t::operator==(const SvgTransform_t &other) const
{
    // Bitwise comparison of the inputs: NaN == NaN here, so an invalid transform does not count as a change every frame.
    auto same = [](double a, double b) { return a == b || (std::isnan(a) && std::isnan(b)); };
    return same(TranslateX, other.TranslateX) && same(TranslateY, other.TranslateY) && same(ScaleX, other.ScaleX) && same(ScaleY, other.ScaleY) && same(Rotate, other.Rotate);
}

bool SvgElementOverride_t::operator==(const SvgElementOverride_t &other) const
{
    return Fill == other.Fill && Stroke == other.Stroke && Hidden == other.Hidden && Transform == other.Transform;
}

// ----- SvgInstance_t -----------------------------------------------------------------------------------------------------------------------

SvgInstance_t::SvgInstance_t(std::shared_ptr<Details::SvgLibraryCore_t> library, std::string source)
    : _Library(std::move(library))
    , _SourceName(std::move(source))
{
}

SvgInstance_t::~SvgInstance_t() = default;

void SvgInstance_t::SetSource(std::string source)
{
    if (source == _SourceName)
        return;
    _SourceName = std::move(source);
    Reset();
}

void SvgInstance_t::SetOverrides(std::map<std::string, SvgElementOverride_t> overrides)
{
    if (overrides == _Overrides)
        return;
    _Overrides = std::move(overrides);
    ++_OverridesVersion;
}

void SvgInstance_t::Reset()
{
    _Current = SvgRaster_t();
    _CurrentSource.reset();
    _CurrentOverridesVersion = 0;
    _CurrentWarnings.clear();
}

SvgRasterResult_t SvgInstance_t::Rasterize(uint32_t width, uint32_t height)
{
    AssertInAnyUiQueue();
    SvgRasterResult_t out;
    auto fail = [&](SvgStatus_e status, std::string message)
    {
        Reset();
        out.Result = {status, std::move(message)};
        out.Raster = SvgRaster_t();
        return out;
    };
    if (_Library == nullptr)
        return fail(SvgStatus_e::NotFound, "no SVG library");
    Details::SvgLibraryCore_t &core                          = *_Library;
    const std::shared_ptr<const Details::SvgSource_t> source = core.Find(_SourceName);
    if (source == nullptr)
        return fail(SvgStatus_e::NotFound, "no SVG source named '" + _SourceName + "'");
    if (width == 0 || height == 0)
    {
        Reset();
        return out; // Nothing to draw.
    }
    const uint64_t pixels = static_cast<uint64_t>(width) * height;
    if (width > core.Limits.MaxRasterAxis || height > core.Limits.MaxRasterAxis || pixels > core.Limits.MaxRasterPixels)
        return fail(
            SvgStatus_e::LimitExceeded,
            "SVG '" + _SourceName + "': a raster of " + std::to_string(width) + "x" + std::to_string(height) + " pixels exceeds the limits (" +
                std::to_string(core.Limits.MaxRasterAxis) + " per axis, " + std::to_string(core.Limits.MaxRasterPixels) + " in total)");

    if (!_Current.IsEmpty() && _CurrentSource == source && _CurrentOverridesVersion == _OverridesVersion && _Current.Width == width && _Current.Height == height)
    {
        out.Raster   = _Current;
        out.Warnings = _CurrentWarnings;
        return out;
    }

    try
    {
        // The overrides, resolved against this source.
        std::vector<std::string> warnings;
        std::string css;
        std::map<std::string, std::string, std::less<>> transforms;
        for (const auto &[id, element] : _Overrides)
        {
            const auto found = source->Document.Ids.find(id);
            if (found == source->Document.Ids.end())
            {
                warnings.push_back("SVG '" + _SourceName + "': no element with id '" + id + "'");
                continue;
            }
            std::string declarations;
            auto paint = [&](const std::string &text, const char *property)
            {
                if (text.empty())
                    return;
                ImVec4 color;
                if (!TryParseColor(text, color))
                {
                    warnings.push_back("SVG '" + _SourceName + "', element '" + id + "': invalid " + property + " color '" + text + "'");
                    return;
                }
                declarations +=
                    std::string(property) + ":" + HexColor(color) + " !important;" + property + "-opacity:" + Details::FormatSvgNumber(ClampAlpha(color.w)) + " !important;";
            };
            paint(element.Fill, "fill");
            paint(element.Stroke, "stroke");
            if (element.Hidden)
                declarations += "display:none !important;";
            if (!declarations.empty())
                css += "#" + id + "{" + declarations + "}";

            if (element.Transform)
            {
                const SvgTransform_t &t = *element.Transform;
                // Finite and of a sane magnitude (the backend computes in float, see the validator).
                auto bounded      = [](double v) { return std::isfinite(v) && std::fabs(v) <= 1e6; };
                const bool finite = bounded(t.TranslateX) && bounded(t.TranslateY) && bounded(t.ScaleX) && bounded(t.ScaleY) && bounded(t.Rotate);
                if (!finite)
                    warnings.push_back("SVG '" + _SourceName + "', element '" + id + "': the transform has a component that is not finite or beyond 1e6; ignored");
                else if (!Details::IsTransformableSvgElement(found->second))
                    warnings.push_back("SVG '" + _SourceName + "', element '" + id + "': <" + found->second + "> cannot be transformed; ignored");
                else if (t != SvgTransform_t())
                {
                    using Details::FormatSvgNumber;
                    transforms[id] = "translate(" + FormatSvgNumber(t.TranslateX) + " " + FormatSvgNumber(t.TranslateY) + ") rotate(" + FormatSvgNumber(t.Rotate) + ") scale(" +
                                     FormatSvgNumber(t.ScaleX) + " " + FormatSvgNumber(t.ScaleY) + ")";
                }
            }
        }

        // At most one raster per instance: the previous one is dropped before the new one is admitted (it keeps counting until it is released).
        Reset();
        const uint64_t bytes = pixels * 8u;
        if (!core.Admit(bytes))
        {
            out.Warnings = std::move(warnings);
            // No live count in the message: it is reported once while it stays the same.
            return fail(
                SvgStatus_e::LimitExceeded,
                "SVG '" + _SourceName + "': the raster budget of " + std::to_string(core.Limits.MaxRasterBytes) + " bytes cannot hold " + std::to_string(bytes) +
                    " more; retried when rasters are released");
        }
        std::shared_ptr<std::vector<uint8_t>> buffer;
        try
        {
            std::shared_ptr<Details::SvgLibraryCore_t> owner = _Library;
            buffer                                           = std::shared_ptr<std::vector<uint8_t>>(
                new std::vector<uint8_t>(static_cast<size_t>(pixels) * 4u),
                [owner, bytes](std::vector<uint8_t> *data)
                {
                    delete data;
                    owner->Release(bytes);
                });
        }
        catch (...)
        {
            core.Release(bytes);
            throw;
        }

        const std::string canonical = transforms.empty() ? source->Canonical : Details::SerializeSvg(source->Document.Root, transforms);
        const SvgResult_t rendered  = Details::SvgBackendRender(canonical, css, width, height, buffer->data());
        if (!rendered.Ok())
        {
            out.Warnings = std::move(warnings);
            return fail(rendered.Status, "SVG '" + _SourceName + "': " + rendered.Message);
        }
        core.RasterCount.fetch_add(1, std::memory_order_acq_rel);

        _Current.Width           = width;
        _Current.Height          = height;
        _Current.Pixels          = std::move(buffer);
        _Current.Serial          = core.NextSerial.fetch_add(1, std::memory_order_acq_rel);
        _CurrentSource           = source;
        _CurrentOverridesVersion = _OverridesVersion;
        _CurrentWarnings         = warnings;

        out.Raster     = _Current;
        out.Warnings   = std::move(warnings);
        out.Rasterized = true;
        return out;
    }
    catch (const std::exception &e)
    {
        return fail(SvgStatus_e::LimitExceeded, "SVG '" + _SourceName + "': out of memory: " + e.what());
    }
}

} // namespace OverlayUi
