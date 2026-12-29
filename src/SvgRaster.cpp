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

// The LunaSVG backend: the only file of the library that includes it. It only receives canonical text made by SerializeSvg from a validated document
// (SvgValidate.cpp): no element that loads a resource (image, text, use) can reach it.

#include "SvgInternal.h"

#include <lunasvg.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace OverlayUi::Details
{

namespace
{

std::atomic<uint64_t> g_BackendLoads{0};

std::unique_ptr<lunasvg::Document> Load(const std::string &canonical)
{
    g_BackendLoads.fetch_add(1, std::memory_order_relaxed);
    return lunasvg::Document::loadFromData(canonical.data(), canonical.size());
}

} // namespace

uint64_t SvgBackendLoadCount()
{
    return g_BackendLoads.load(std::memory_order_relaxed);
}

SvgResult_t SvgBackendMeasure(const std::string &canonical, float &width, float &height)
{
    try
    {
        const std::unique_ptr<lunasvg::Document> document = Load(canonical);
        if (document == nullptr)
            return {SvgStatus_e::BackendFailed, "LunaSVG could not load the document"};
        width  = document->width();
        height = document->height();
        if (!(width > 0.0f) || !(height > 0.0f) || !std::isfinite(width) || !std::isfinite(height))
            return {SvgStatus_e::BackendFailed, "the document has no positive intrinsic size (give it a width and a height, or a viewBox)"};
        return {};
    }
    catch (const std::exception &e)
    {
        return {SvgStatus_e::BackendFailed, std::string("LunaSVG failed: ") + e.what()};
    }
}

void ConvertPremultipliedArgbToRgba(const uint8_t *argb, int stride, uint32_t width, uint32_t height, uint8_t *rgba)
{
    for (uint32_t y = 0; y < height; ++y)
    {
        const auto *row = reinterpret_cast<const uint32_t *>(argb + static_cast<size_t>(y) * static_cast<size_t>(stride));
        uint8_t *out    = rgba + static_cast<size_t>(y) * width * 4u;
        for (uint32_t x = 0; x < width; ++x)
        {
            const uint32_t pixel = row[x];
            const uint32_t a     = pixel >> 24;
            uint32_t r           = (pixel >> 16) & 0xFF;
            uint32_t g           = (pixel >> 8) & 0xFF;
            uint32_t b           = pixel & 0xFF;
            if (a == 0)
            {
                r = g = b = 0;
            }
            else if (a != 255)
            {
                // Rounded division; a premultiplied channel never exceeds alpha, min() guards a backend that would.
                r = std::min<uint32_t>(255, (r * 255 + a / 2) / a);
                g = std::min<uint32_t>(255, (g * 255 + a / 2) / a);
                b = std::min<uint32_t>(255, (b * 255 + a / 2) / a);
            }
            out[x * 4 + 0] = static_cast<uint8_t>(r);
            out[x * 4 + 1] = static_cast<uint8_t>(g);
            out[x * 4 + 2] = static_cast<uint8_t>(b);
            out[x * 4 + 3] = static_cast<uint8_t>(a);
        }
    }
}

SvgResult_t SvgBackendRender(const std::string &canonical, const std::string &overrideCss, uint32_t width, uint32_t height, uint8_t *rgba)
{
    try
    {
        const std::unique_ptr<lunasvg::Document> document = Load(canonical);
        if (document == nullptr)
            return {SvgStatus_e::BackendFailed, "LunaSVG could not load the document"};
        // After the rules of the document: an `!important` override wins over every declaration of the document (LunaSVG keeps the later of two
        // declarations of the same weight).
        if (!overrideCss.empty())
            document->applyStyleSheet(overrideCss);

        const float documentWidth  = document->width();
        const float documentHeight = document->height();
        if (!(documentWidth > 0.0f) || !(documentHeight > 0.0f))
            return {SvgStatus_e::BackendFailed, "the document has no positive intrinsic size"};

        lunasvg::Bitmap bitmap(static_cast<int>(width), static_cast<int>(height));
        if (bitmap.isNull())
            return {SvgStatus_e::BackendFailed, "LunaSVG could not allocate the bitmap"};
        bitmap.clear(0);
        const float scale = std::min(static_cast<float>(width) / documentWidth, static_cast<float>(height) / documentHeight);
        const float dx    = (static_cast<float>(width) - documentWidth * scale) * 0.5f;
        const float dy    = (static_cast<float>(height) - documentHeight * scale) * 0.5f;
        document->render(bitmap, lunasvg::Matrix(scale, 0.0f, 0.0f, scale, dx, dy));

        ConvertPremultipliedArgbToRgba(bitmap.data(), bitmap.stride(), width, height, rgba);
        return {};
    }
    catch (const std::exception &e)
    {
        return {SvgStatus_e::BackendFailed, std::string("LunaSVG failed: ") + e.what()};
    }
}

} // namespace OverlayUi::Details
