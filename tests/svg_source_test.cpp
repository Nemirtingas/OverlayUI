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

// SvgLibrary_t and SvgInstance_t (Svg.h): validation of the sources (subset, security, limits, atomic registration), and rasterization with
// per-instance overrides, checked on pixels.

#include "ControlTestSupport.h"

#include "SvgInternal.h"

#include <OverlayUi/Svg.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

// A 20x20 document (user units = pixels at 20x20).
std::string Doc(const std::string &body, const std::string &rootAttributes = R"~(width="20" height="20" viewBox="0 0 20 20")~")
{
    return R"~(<svg xmlns="http://www.w3.org/2000/svg" )~" + rootAttributes + ">" + body + "</svg>";
}

struct Rgba_t
{
    int R = 0, G = 0, B = 0, A = 0;
};

Rgba_t At(const SvgRaster_t &raster, uint32_t x, uint32_t y)
{
    Rgba_t pixel;
    if (raster.IsEmpty() || x >= raster.Width || y >= raster.Height)
        return pixel;
    const uint8_t *p = raster.Pixels->data() + (static_cast<size_t>(y) * raster.Width + x) * 4;
    pixel.R          = p[0];
    pixel.G          = p[1];
    pixel.B          = p[2];
    pixel.A          = p[3];
    return pixel;
}

bool Is(const Rgba_t &pixel, int r, int g, int b, int a, int tolerance = 2)
{
    const bool ok = std::abs(pixel.R - r) <= tolerance && std::abs(pixel.G - g) <= tolerance && std::abs(pixel.B - b) <= tolerance && std::abs(pixel.A - a) <= tolerance;
    if (!ok)
        std::fprintf(stderr, "    pixel (%d, %d, %d, %d), expected (%d, %d, %d, %d)\n", pixel.R, pixel.G, pixel.B, pixel.A, r, g, b, a);
    return ok;
}

bool IsRed(const Rgba_t &p)
{
    return Is(p, 255, 0, 0, 255);
}
bool IsBlue(const Rgba_t &p)
{
    return Is(p, 0, 0, 255, 255);
}
bool IsClear(const Rgba_t &p)
{
    return Is(p, 0, 0, 0, 0);
}

SvgRaster_t Render(SvgInstance_t &instance, uint32_t width = 20, uint32_t height = 20)
{
    SvgRasterResult_t result = instance.Rasterize(width, height);
    if (!result.Result.Ok())
        std::fprintf(stderr, "    Rasterize: %s\n", result.Result.Message.c_str());
    CHECK(result.Result.Ok());
    return result.Raster;
}

SvgResult_t Register(SvgLibrary_t &library, const std::string &name, const std::string &bytes)
{
    return library.Register(name, bytes);
}

void ExpectRefused(const std::string &document, SvgStatus_e status, const char *messagePart = nullptr)
{
    SvgLibrary_t library;
    const uint64_t loads     = Details::SvgBackendLoadCount();
    const SvgResult_t result = library.Register("doc", document);
    if (result.Status != status)
        std::fprintf(stderr, "    expected status %d, got %d (%s) for %s\n", static_cast<int>(status), static_cast<int>(result.Status), result.Message.c_str(), document.c_str());
    CHECK(result.Status == status);
    CHECK(!result.Message.empty());
    if (messagePart != nullptr && result.Message.find(messagePart) == std::string::npos)
    {
        std::fprintf(stderr, "    message '%s' lacks '%s'\n", result.Message.c_str(), messagePart);
        CHECK(false);
    }
    CHECK(!library.Contains("doc"));
    CHECK(Details::SvgBackendLoadCount() == loads); // A refused document never reaches LunaSVG.
}

// ----- Registration -----------------------------------------------------------------------------------------------------------------------

void AValidNestedDocumentRegisters()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    const std::string document = R"~(<?xml version="1.0" encoding="UTF-8"?>
<!-- a comment -->
<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="40" height="20" viewBox="0 0 40 20">
  <title>Machine</title>
  <defs>
    <linearGradient id="grad" x1="0" y1="0" x2="1" y2="0"><stop offset="0%" stop-color="red"/><stop offset="1" stop-color="#00f"/></linearGradient>
    <linearGradient id="grad2" xlink:href="#grad"/>
    <clipPath id="clip"><rect x="0" y="0" width="10" height="10"/></clipPath>
  </defs>
  <style type="text/css"><![CDATA[ g > rect.lamp, #dial { stroke: black; stroke-width: 1 } ]]></style>
  <g id="body" transform="translate(1, 1) rotate(0)" opacity="0.9">
    <g id="inner"><rect id="lamp" class="lamp on" x="1" y="1" width="5" height="5" rx="1" fill="url(#grad) red" clip-path="url(#clip)"/></g>
    <circle id="dial" cx="20" cy="10" r="4" style="fill: rgb(0, 128, 255); fill-opacity: .5"/>
    <path id="needle" d="M20 10 L 24 10 l1,1 h1 v-1 a 2 2 0 011 1 z M0 0 C1 1 2 2 3 3 S 4 4 5 5 Q 6 6 7 7 T 8 8"/>
    <polygon points="1,1 2,2 3,1"/><polyline points="1 1 2 2"/><line x1="0" y1="0" x2="5" y2="5" stroke="currentColor"/>
    <ellipse cx="30" cy="10" rx="3" ry="2" fill="&#x23;ff0000"/>
  </g>
</svg>)~";
    const SvgResult_t result   = Register(library, "machine", document);
    if (!result.Ok())
        std::fprintf(stderr, "    %s\n", result.Message.c_str());
    CHECK(result.Ok());
    CHECK(library.Contains("machine"));
    CHECK(library.SourceCount() == 1);
    CHECK(library.SourceBytes() == document.size());
    const std::optional<ImVec2> size = library.IntrinsicSize("machine");
    CHECK(size && size->x == 40.0f && size->y == 20.0f);
    CHECK(!library.IntrinsicSize("other"));
    CHECK(library.Register("", document).Status == SvgStatus_e::InvalidName);
}

void MalformedAndUnsupportedDocumentsAreRefused()
{
    QueueFixture_t f;
    // XML.
    ExpectRefused(R"~(<svg xmlns="http://www.w3.org/2000/svg" width="20" height="20"><g></svg>)~", SvgStatus_e::Malformed, "closes <g>");
    ExpectRefused(R"~(<svg width="20" height="20">)~", SvgStatus_e::Malformed, "not closed");
    ExpectRefused(Doc(R"~(<rect x="1" x="2"/>)~"), SvgStatus_e::Malformed, "duplicate attribute");
    ExpectRefused(Doc(R"~(<rect x=1/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc("") + "<g/>", SvgStatus_e::Malformed, "after the root");
    ExpectRefused("<g/>", SvgStatus_e::Unsupported, "root element must be <svg>");
    ExpectRefused(Doc("<!-- a -- b -->"), SvgStatus_e::Malformed);
    ExpectRefused(std::string("<svg width=\"20\" height=\"20\">\x01</svg>"), SvgStatus_e::Malformed, "control character");
    ExpectRefused(std::string("<svg width=\"20\" height=\"20\" id=\"\xC3\x28\"/>"), SvgStatus_e::Malformed, "UTF-8");
    ExpectRefused(Doc(R"~(<rect fill="&#0;"/>)~"), SvgStatus_e::Malformed, "character reference");
    ExpectRefused(R"~(<?xml version="1.0" encoding="ISO-8859-1"?>)~" + Doc(""), SvgStatus_e::Unsupported, "UTF-8");
    // Entities and DOCTYPE: no declaration, no external entity.
    ExpectRefused(R"~(<!DOCTYPE svg [<!ENTITY x SYSTEM "file:///etc/passwd">]>)~" + Doc("<rect/>"), SvgStatus_e::Unsupported, "DOCTYPE");
    ExpectRefused(Doc(R"~(<rect fill="&x;"/>)~"), SvgStatus_e::Unsupported, "entity");
    ExpectRefused(Doc(R"~(<?xml-stylesheet href="a.css"?>)~"), SvgStatus_e::Unsupported, "processing instruction");
    ExpectRefused(R"~(<?xml-stylesheet href="a.css"?>)~" + Doc(""), SvgStatus_e::Unsupported, "processing instruction");
    // Elements that are outside the subset (resources, scripts, text, animation, filters, foreign content).
    for (const char *element :
         {R"~(<script>alert(1)</script>)~",
          R"~(<image href="C:/Windows/win.ini" width="5" height="5"/>)~",
          R"~(<image href="data:image/png;base64,AAAA"/>)~",
          R"~(<text x="1" y="1">a</text>)~",
          R"~(<use href="#a"/>)~",
          R"~(<foreignObject/>)~",
          R"~(<animate attributeName="x"/>)~",
          R"~(<filter id="f"/>)~",
          R"~(<pattern id="p"/>)~",
          R"~(<mask id="m"/>)~",
          R"~(<a href="http://example.com"/>)~"})
        ExpectRefused(Doc(element), SvgStatus_e::Unsupported, "not supported");
    ExpectRefused(Doc("<svg/>"), SvgStatus_e::Unsupported, "not allowed here"); // A nested <svg>.
    ExpectRefused(Doc(R"~(<rect>text</rect>)~"), SvgStatus_e::Unsupported, "text content");
    ExpectRefused(Doc(R"~(<g><![CDATA[x]]></g>)~"), SvgStatus_e::Unsupported, "CDATA");
    ExpectRefused(Doc(R"~(<stop offset="0"/>)~"), SvgStatus_e::Unsupported, "not allowed here");
    ExpectRefused(Doc(R"~(<rect><rect/></rect>)~"), SvgStatus_e::Unsupported, "not allowed here");
    // Attributes and values.
    ExpectRefused(Doc(R"~(<rect onclick="x()"/>)~"), SvgStatus_e::Unsupported, "attribute 'onclick'");
    ExpectRefused(Doc(R"~(<rect font-family="Arial"/>)~"), SvgStatus_e::Unsupported);
    ExpectRefused(Doc(R"~(<rect xml:space="preserve"/>)~"), SvgStatus_e::Unsupported);
    ExpectRefused(R"~(<svg xmlns="http://evil.example/ns" width="20" height="20"/>)~", SvgStatus_e::Unsupported, "namespace");
    ExpectRefused(Doc(R"~(<rect fill="url(file.svg#a)"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect fill="url(data:image/svg+xml;base64,AAAA)"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect fill="url(http://example.com/#a)"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect fill="url(&#x66;ile:///x#a)"/>)~"), SvgStatus_e::Malformed); // Character references are decoded before validation.
    ExpectRefused(Doc(R"~(<rect clip-path="url(other.svg#c)"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<defs><linearGradient id="g" href="other.svg#g"/></defs>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<defs><linearGradient id="g" xlink:href="http://example.com/a.svg#g"/></defs>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect fill="notacolor"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect fill="rgb(1,2,3,)"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect x="1em"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect transform="translate(1,2,3)"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect transform="rotate(1 2)"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<path d="L 1 1"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<path d="M 1"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<path d="M 1 1 X 2"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<polygon points="1 2 3"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(R"~(<svg width="20" height="20" viewBox="0 0 -1 5"/>)~", SvgStatus_e::Malformed);
    ExpectRefused(R"~(<svg width="20" height="20" transform="scale(2)"/>)~", SvgStatus_e::Unsupported);
    ExpectRefused(Doc(R"~(<rect id="1a"/>)~"), SvgStatus_e::Malformed, "ids must match");
    ExpectRefused(Doc(R"~(<rect id="a.b"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect class="a b!"/>)~"), SvgStatus_e::Malformed);
    // CSS.
    ExpectRefused(Doc(R"~(<style>@import url(a.css);</style>)~"), SvgStatus_e::Unsupported, "at-rules");
    ExpectRefused(Doc(R"~(<style>@font-face { src: url(a.ttf) }</style>)~"), SvgStatus_e::Unsupported, "at-rules");
    ExpectRefused(Doc(R"~(<style>rect { fill: url(a.svg#x) }</style>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<style>rect { fill: u\72l(a.svg#x) }</style>)~"), SvgStatus_e::Unsupported, "escapes");
    ExpectRefused(Doc(R"~(<style>rect { fill: url("a.svg#x") }</style>)~"), SvgStatus_e::Unsupported, "strings");
    ExpectRefused(Doc(R"~(<style>rect { font-family: serif }</style>)~"), SvgStatus_e::Unsupported, "font-family");
    ExpectRefused(Doc(R"~(<style>rect:hover { fill: red }</style>)~"), SvgStatus_e::Unsupported);
    ExpectRefused(Doc(R"~(<style>rect[x] { fill: red }</style>)~"), SvgStatus_e::Unsupported);
    ExpectRefused(Doc(R"~(<style>rect + rect { fill: red }</style>)~"), SvgStatus_e::Unsupported);
    ExpectRefused(Doc(R"~(<style>image { fill: red }</style>)~"), SvgStatus_e::Unsupported, "unsupported element");
    ExpectRefused(Doc(R"~(<style>rect { fill: red</style>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<style>rect { fill: red !importantx }</style>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<style>/* unterminated</style>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<style>rect { fill: &amp;red }</style>)~"), SvgStatus_e::Unsupported);
    ExpectRefused(Doc(R"~(<rect style="fill: url(http://x/#a)"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect style="behavior: url(#a)"/>)~"), SvgStatus_e::Unsupported);
    ExpectRefused(Doc(R"~(<rect style="fill: red !important"/>)~"), SvgStatus_e::Unsupported, "style attribute");
    // Bounded work for the backend: no dashes, no huge numbers, a bounded number of attributes.
    ExpectRefused(Doc(R"~(<path d="M0 0H1" stroke="#000" stroke-dasharray="1"/>)~"), SvgStatus_e::Unsupported);
    ExpectRefused(Doc(R"~(<style>path { stroke-dashoffset: 1 }</style>)~"), SvgStatus_e::Unsupported);
    ExpectRefused(Doc(R"~(<path d="M0 0H1e30" stroke="#000"/>)~"), SvgStatus_e::Malformed);
    ExpectRefused(Doc(R"~(<rect transform="scale(1e7)"/>)~"), SvgStatus_e::Malformed);
    {
        std::string many = "<rect";
        for (int i = 0; i < 65; ++i)
            many += " a" + std::to_string(i) + "=\"\"";
        ExpectRefused(Doc(many + "/>"), SvgStatus_e::LimitExceeded, "too many attributes");
        std::string flood = "<rect";
        for (int i = 0; i < 100000; ++i)
            flood += " a" + std::to_string(i) + "=\"\"";
        ExpectRefused(Doc(flood + "/>"), SvgStatus_e::LimitExceeded); // Quickly: the 65th attribute stops the reader.
    }
    // A document without size: valid, so the backend measures it, and refuses it.
    SvgLibrary_t library;
    const SvgResult_t sizeless = library.Register("doc", R"~(<svg xmlns="http://www.w3.org/2000/svg"><rect/></svg>)~");
    CHECK(sizeless.Status == SvgStatus_e::BackendFailed);
    CHECK(sizeless.Message.find("intrinsic size") != std::string::npos);
    CHECK(!library.Contains("doc"));
}

void ErrorsHaveAPosition()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    const SvgResult_t result = library.Register("doc", "<svg width=\"20\" height=\"20\">\n  <script/>\n</svg>");
    CHECK(result.Status == SvgStatus_e::Unsupported);
    CHECK(result.Message.find("line 2, column 3") != std::string::npos);
    CHECK(result.Message.find("SVG source 'doc'") != std::string::npos);
}

void DuplicateIdsAreRefusedAndTheSourceSurvives()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    CHECK(Register(library, "doc", Doc(R"~(<rect id="a" width="20" height="20" fill="red"/>)~")).Ok());
    const uint64_t loads        = Details::SvgBackendLoadCount();
    const SvgResult_t duplicate = Register(library, "doc", Doc(R"~(<g id="a"><rect id="a"/></g>)~"));
    CHECK(duplicate.Status == SvgStatus_e::DuplicateId);
    CHECK(duplicate.Message.find("'a'") != std::string::npos);
    CHECK(Details::SvgBackendLoadCount() == loads);
    CHECK(Register(library, "doc", "<svg").Status == SvgStatus_e::Malformed);

    // The previous source is still the one that is drawn.
    SvgInstance_t instance(library.Core(), "doc");
    CHECK(IsRed(At(Render(instance), 10, 10)));

    // A successful replacement is seen at the next rasterization; an unchanged instance does not rasterize again.
    CHECK(!instance.Rasterize(20, 20).Rasterized);
    CHECK(Register(library, "doc", Doc(R"~(<rect id="a" width="20" height="20" fill="blue"/>)~")).Ok());
    const SvgRasterResult_t replaced = instance.Rasterize(20, 20);
    CHECK(replaced.Rasterized);
    CHECK(IsBlue(At(replaced.Raster, 10, 10)));

    // Removal: nothing to draw, then recovery on a new registration.
    CHECK(library.Unregister("doc"));
    CHECK(!library.Unregister("doc"));
    const SvgRasterResult_t missing = instance.Rasterize(20, 20);
    CHECK(missing.Result.Status == SvgStatus_e::NotFound);
    CHECK(missing.Raster.IsEmpty());
    CHECK(instance.Current().IsEmpty());
    CHECK(library.SourceBytes() == 0);
    CHECK(Register(library, "doc", Doc(R"~(<rect id="a" width="20" height="20" fill="red"/>)~")).Ok());
    CHECK(IsRed(At(Render(instance), 10, 10)));
}

void SourceLimitsAreEnforced()
{
    QueueFixture_t f;
    // Bytes per source: the limit itself is accepted, one more byte is not.
    {
        const std::string base = Doc("");
        SvgLimits_t limits;
        limits.MaxSourceBytes = base.size() + 10;
        SvgLibrary_t library(limits);
        const std::string exact = Doc("<!--" + std::string(3, 'x') + "-->"); // base + 10 bytes.
        CHECK(exact.size() == limits.MaxSourceBytes);
        CHECK(library.Register("a", exact).Ok());
        const std::string over    = Doc("<!--" + std::string(4, 'x') + "-->");
        const SvgResult_t refused = library.Register("b", over);
        CHECK(refused.Status == SvgStatus_e::LimitExceeded);
        CHECK(refused.Message.find("limit") != std::string::npos);
    }
    // Number of sources and total bytes; a replacement counts its new size only.
    {
        const std::string document = Doc("");
        SvgLimits_t limits;
        limits.MaxSources          = 2;
        limits.MaxTotalSourceBytes = document.size() * 2;
        SvgLibrary_t library(limits);
        CHECK(library.Register("a", document).Ok());
        CHECK(library.Register("b", document).Ok());
        CHECK(library.Register("c", document).Status == SvgStatus_e::LimitExceeded);
        CHECK(library.Register("a", document).Ok());                                    // Replacing does not add a source.
        CHECK(library.Register("a", Doc("<g/>")).Status == SvgStatus_e::LimitExceeded); // Total bytes.
        CHECK(library.SourceBytes() == document.size() * 2);
        CHECK(library.Unregister("b"));
        CHECK(library.Register("a", Doc("<g/>")).Ok());
        CHECK(library.Register("c", Doc("")).Status == SvgStatus_e::LimitExceeded); // Total bytes again (the source count allows it).
    }
    // Elements and nesting.
    {
        SvgLimits_t limits;
        limits.MaxElements = 3; // svg + 2.
        limits.MaxDepth    = 3; // svg > g > g.
        SvgLibrary_t library(limits);
        CHECK(library.Register("a", Doc("<g/><g/>")).Ok());
        const SvgResult_t elements = library.Register("b", Doc("<g/><g/><g/>"));
        CHECK(elements.Status == SvgStatus_e::LimitExceeded);
        CHECK(elements.Message.find("too many elements") != std::string::npos);
        CHECK(library.Register("c", Doc("<g><g/></g>")).Ok());
        const SvgResult_t depth = library.Register("d", Doc("<g><g><g/></g></g>"));
        CHECK(depth.Status == SvgStatus_e::LimitExceeded);
        CHECK(depth.Message.find("nested") != std::string::npos);
    }
    // A very deep document is refused by the default limit without exhausting the stack.
    {
        SvgLibrary_t library;
        std::string body;
        for (int i = 0; i < 100000; ++i)
            body += "<g>";
        const SvgResult_t deep = library.Register("deep", Doc(body));
        CHECK(deep.Status == SvgStatus_e::LimitExceeded);
    }
}

// ----- Rasterization -----------------------------------------------------------------------------------------------------------------------

void PixelsAreStraightRgbaWithTheViewBox()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    // A viewBox of 10x10 in a 20x20 document: the rect covers the left half.
    CHECK(Register(library, "doc", Doc(R"~(<rect x="0" y="0" width="5" height="10" fill="#ff000080"/>)~", R"~(width="20" height="20" viewBox="0 0 10 10")~")).Ok());
    SvgInstance_t instance(library.Core(), "doc");
    const SvgRaster_t raster = Render(instance);
    CHECK(raster.Width == 20 && raster.Height == 20);
    CHECK(raster.Pixels->size() == 20u * 20u * 4u);
    CHECK(Is(At(raster, 5, 10), 255, 0, 0, 128)); // Straight alpha: the color is not darkened.
    CHECK(IsClear(At(raster, 15, 10)));

    // A larger, wider raster: scaled uniformly and centered (the 40x80 raster draws the 20x20 document at 40x40, 20 rows below the top).
    const SvgRaster_t tall = Render(instance, 40, 80);
    CHECK(tall.Width == 40 && tall.Height == 80);
    CHECK(IsClear(At(tall, 5, 10)));
    CHECK(Is(At(tall, 5, 30), 255, 0, 0, 128));
    CHECK(IsClear(At(tall, 30, 30)));
    CHECK(IsClear(At(tall, 5, 70)));

    // Anti-aliased edges keep their color: a circle edge pixel is partly transparent and still pure red.
    CHECK(Register(library, "circle", Doc(R"~(<circle cx="10" cy="10" r="7.5" fill="red"/>)~")).Ok());
    SvgInstance_t circle(library.Core(), "circle");
    const SvgRaster_t round = Render(circle);
    bool partial            = false;
    for (uint32_t y = 0; y < 20; ++y)
    {
        for (uint32_t x = 0; x < 20; ++x)
        {
            const Rgba_t p = At(round, x, y);
            if (p.A > 0 && p.A < 255)
            {
                partial = true;
                CHECK(p.R == 255 && p.G == 0 && p.B == 0);
            }
            if (p.A == 0)
                CHECK(p.R == 0 && p.G == 0 && p.B == 0);
        }
    }
    CHECK(partial);
}

void ConversionHandlesStrideAndAlpha()
{
    // Two pixels per row, a stride of 12 bytes (4 bytes of padding), premultiplied ARGB in native order.
    const uint32_t rows[2][3] = {{0xFF102030u, 0x80400000u, 0xDEADBEEFu}, {0x00000000u, 0x40102030u, 0xDEADBEEFu}};
    uint8_t out[2 * 2 * 4]    = {};
    Details::ConvertPremultipliedArgbToRgba(reinterpret_cast<const uint8_t *>(rows), 12, 2, 2, out);
    CHECK(out[0] == 0x10 && out[1] == 0x20 && out[2] == 0x30 && out[3] == 0xFF);
    CHECK(out[4] == 0x80 && out[5] == 0 && out[6] == 0 && out[7] == 0x80); // 0x40 * 255 / 0x80, rounded.
    CHECK(out[8] == 0 && out[9] == 0 && out[10] == 0 && out[11] == 0);
    CHECK(out[12] == 0x40 && out[13] == 0x80 && out[14] == 0xBF && out[15] == 0x40); // 0x10, 0x20, 0x30 unpremultiplied by 0x40.
}

void OverridesAreIsolatedAndWinOverTheDocument()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    // Note: OverlayUI colors have no names ("#f00", not "red"): TryParseColor.
    // Every way the document can style the rects, `!important` included, with selectors heavier than an id.
    const std::string document = Doc(R"~(
        <style>svg g#g1 > rect#a.c { fill: blue !important } #b { fill: blue !important }</style>
        <g id="g1"><rect id="a" class="c" x="0" y="0" width="10" height="10" fill="green"/></g>
        <rect id="b" x="10" y="0" width="10" height="10" style="fill: green"/>
        <rect id="c" x="0" y="10" width="10" height="10" fill="blue" stroke="none"/>)~");
    CHECK(Register(library, "doc", document).Ok());
    SvgInstance_t first(library.Core(), "doc");
    SvgInstance_t second(library.Core(), "doc");

    CHECK(IsBlue(At(Render(first), 5, 5)));
    CHECK(IsBlue(At(Render(first), 15, 5)));

    first.SetOverrides({{"a", {"#ff0000", "", false, std::nullopt}}, {"b", {"#f00", "", false, std::nullopt}}, {"c", {"#ff000080", "", false, std::nullopt}}});
    const SvgRaster_t overridden = Render(first);
    CHECK(IsRed(At(overridden, 5, 5)));
    CHECK(IsRed(At(overridden, 15, 5)));
    CHECK(Is(At(overridden, 5, 15), 255, 0, 0, 128)); // The alpha of the color replaces the fill opacity.

    // The other instance and the source are untouched.
    const SvgRaster_t other = Render(second);
    CHECK(IsBlue(At(other, 5, 5)));
    CHECK(IsBlue(At(other, 5, 15)));

    // Removing the overrides gives the document back.
    first.SetOverrides({});
    const SvgRaster_t restored = Render(first);
    CHECK(IsBlue(At(restored, 5, 5)));
    CHECK(IsBlue(At(restored, 15, 5)));
    CHECK(IsBlue(At(restored, 5, 15)));
}

// An empty rule is accepted and dropped: LunaSVG would stop reading the sheet at it and ignore the rules after it.
void EmptyRulesDoNotHideTheRestOfTheSheet()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    CHECK(Register(library, "doc", Doc(R"~(<style>rect{} #a{fill:#ff0000}</style><rect id="a" width="20" height="20" fill="#0000ff" style=""/>)~")).Ok());
    SvgInstance_t instance(library.Core(), "doc");
    CHECK(IsRed(At(Render(instance), 10, 10)));
}

void StrokeAndInheritance()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    // The group has no paint of its own; one child inherits, the other has its own fill. A wide stroke on a line shows the stroke override.
    CHECK(Register(library, "doc", Doc(R"~(
        <g id="group" fill="blue"><rect id="inherits" x="0" y="0" width="10" height="10"/><rect id="own" x="10" y="0" width="10" height="10" fill="blue"/></g>
        <line id="line" x1="0" y1="15" x2="20" y2="15" stroke="blue" stroke-width="4"/>)~"))
              .Ok());
    SvgInstance_t instance(library.Core(), "doc");
    instance.SetOverrides({{"group", {"rgb(255, 0, 0)", "", false, std::nullopt}}, {"line", {"", "#ff0000", false, std::nullopt}}});
    const SvgRaster_t raster = Render(instance);
    CHECK(IsRed(At(raster, 5, 5)));   // Inherited from the group.
    CHECK(IsBlue(At(raster, 15, 5))); // Its own fill wins over inheritance.
    CHECK(IsRed(At(raster, 10, 15))); // Stroke.
}

void VisibilityHidesDescendantsAndKeepsHiddenAncestors()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    CHECK(Register(library, "doc", Doc(R"~(
        <g id="group"><rect id="a" x="0" y="0" width="10" height="10" fill="red"/></g>
        <g id="hidden" display="none"><rect id="b" x="10" y="0" width="10" height="10" fill="red"/></g>)~"))
              .Ok());
    SvgInstance_t instance(library.Core(), "doc");
    CHECK(IsRed(At(Render(instance), 5, 5)));
    CHECK(IsClear(At(Render(instance), 15, 5)));

    instance.SetOverrides({{"group", {"", "", true, std::nullopt}}});
    CHECK(IsClear(At(Render(instance), 5, 5))); // The child of a hidden group.

    // Visible (no Hidden) on a child of a hidden ancestor does not show it.
    instance.SetOverrides({{"b", {"", "", false, std::nullopt}}});
    CHECK(IsClear(At(Render(instance), 15, 5)));

    instance.SetOverrides({});
    CHECK(IsRed(At(Render(instance), 5, 5)));
}

void TransformsComposeInParentCoordinates()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    // A 2x2 square at the origin of its own coordinates, moved by its own transform to (5, 0), inside a group translated by (0, 10).
    CHECK(Register(library, "doc", Doc(R"~(
        <rect id="free" x="0" y="0" width="2" height="2" fill="red" transform="translate(5 0)"/>
        <g id="g" transform="translate(0 10)"><rect id="nested" x="0" y="0" width="2" height="2" fill="blue"/></g>
        <defs><linearGradient id="grad"/></defs>)~"))
              .Ok());
    SvgInstance_t instance(library.Core(), "doc");
    CHECK(IsRed(At(Render(instance), 6, 1)));

    // Translate only: (5, 0) + (10, 0).
    SvgTransform_t move;
    move.TranslateX = 10.0;
    instance.SetOverrides({{"free", {"", "", false, move}}});
    SvgRaster_t raster = Render(instance);
    CHECK(IsClear(At(raster, 6, 1)));
    CHECK(IsRed(At(raster, 16, 1)));

    // M = Translate(10, 10) * Rotate(90) * M_element: the point (6, 1) of the parent goes to (-1, 6) then (9, 16). With the element transform last,
    // the square ends up at x in [8, 10], y in [15, 17]; applied the other way it would be elsewhere.
    SvgTransform_t turn;
    turn.TranslateX = 10.0;
    turn.TranslateY = 10.0;
    turn.Rotate     = 90.0;
    instance.SetOverrides({{"free", {"", "", false, turn}}});
    raster = Render(instance);
    CHECK(IsRed(At(raster, 9, 16)));
    CHECK(IsClear(At(raster, 6, 1)));
    CHECK(IsClear(At(raster, 15, 5)));

    // Scale about the parent origin: (5..7) * 2 = (10..14).
    SvgTransform_t scale;
    scale.ScaleX = 2.0;
    scale.ScaleY = 2.0;
    instance.SetOverrides({{"free", {"", "", false, scale}}});
    raster = Render(instance);
    CHECK(IsRed(At(raster, 13, 3)));
    CHECK(IsClear(At(raster, 6, 1)));

    // Nested: the override moves in the coordinates of the group, which are still translated by (0, 10).
    SvgTransform_t nested;
    nested.TranslateX = 5.0;
    instance.SetOverrides({{"nested", {"", "", false, nested}}});
    raster = Render(instance);
    CHECK(IsBlue(At(raster, 6, 11)));
    CHECK(IsClear(At(raster, 1, 11)));

    // No drift: the same override again gives the same pixels, and removing it gives the document back.
    instance.SetOverrides({{"free", {"", "", false, turn}}});
    CHECK(IsRed(At(Render(instance), 9, 16)));
    instance.SetOverrides({{"free", {"", "", false, turn}}});
    CHECK(IsRed(At(Render(instance), 9, 16)));
    instance.SetOverrides({});
    CHECK(IsRed(At(Render(instance), 6, 1)));
}

void InvalidOverridesAreReportedAndIgnored()
{
    QueueFixture_t f;
    SvgLibrary_t library;
    CHECK(Register(library, "doc", Doc(R"~(<rect id="a" x="0" y="0" width="2" height="2" fill="red"/><defs><linearGradient id="grad"/></defs>)~")).Ok());
    SvgInstance_t instance(library.Core(), "doc");

    SvgTransform_t bad;
    bad.TranslateX = 10.0;
    bad.Rotate     = std::nan("");
    SvgTransform_t infinite;
    infinite.ScaleX = INFINITY;
    instance.SetOverrides(
        {{"missing", {"#f00", "", false, std::nullopt}}, {"a", {"not a color", "", false, bad}}, {"grad", {"", "", false, SvgTransform_t{1.0, 0.0, 1.0, 1.0, 0.0}}}});
    SvgRasterResult_t result = instance.Rasterize(20, 20);
    CHECK(result.Result.Ok());
    CHECK(result.Warnings.size() == 4);
    auto has = [&](const char *text)
    {
        for (const std::string &warning : result.Warnings)
        {
            if (warning.find(text) != std::string::npos)
                return true;
        }
        std::fprintf(stderr, "    no warning with '%s'\n", text);
        return false;
    };
    CHECK(has("no element with id 'missing'"));
    CHECK(has("invalid fill color 'not a color'"));
    CHECK(has("not finite or beyond 1e6"));
    CHECK(has("<linearGradient> cannot be transformed"));
    CHECK(IsRed(At(result.Raster, 1, 1))); // The whole transform was ignored: the source position.

    // The same warnings come with the reused raster; correcting the values clears them.
    CHECK(instance.Rasterize(20, 20).Warnings.size() == 4);
    instance.SetOverrides({{"a", {"", "", false, infinite}}});
    CHECK(instance.Rasterize(20, 20).Warnings.size() == 1);
    instance.SetOverrides({{"a", {"#0000ffff", "", false, std::nullopt}}});
    result = instance.Rasterize(20, 20);
    CHECK(result.Warnings.empty());
    CHECK(IsBlue(At(result.Raster, 1, 1)));
}

void RasterLimitsAndBudget()
{
    QueueFixture_t f;
    SvgLimits_t limits;
    limits.MaxRasterAxis   = 64;
    limits.MaxRasterPixels = 64 * 32;
    limits.MaxRasterBytes  = 20 * 20 * 8 * 2; // Two 20x20 rasters.
    SvgLibrary_t library(limits);
    CHECK(Register(library, "doc", Doc(R"~(<rect width="20" height="20" fill="red"/>)~")).Ok());

    SvgInstance_t a(library.Core(), "doc");
    CHECK(a.Rasterize(65, 1).Result.Status == SvgStatus_e::LimitExceeded);
    CHECK(a.Rasterize(64, 33).Result.Status == SvgStatus_e::LimitExceeded); // Pixels.
    CHECK(a.Rasterize(64, 32).Result.Status == SvgStatus_e::LimitExceeded); // The budget (64*32*8 > 6400).
    CHECK(library.RasterBytes() == 0);
    CHECK(a.Rasterize(0, 20).Result.Ok() && a.Current().IsEmpty()); // Nothing to draw.

    // Caching: the same inputs do not rasterize again.
    const uint64_t before = library.RasterCount();
    CHECK(a.Rasterize(20, 20).Rasterized);
    CHECK(!a.Rasterize(20, 20).Rasterized);
    CHECK(library.RasterCount() == before + 1);
    CHECK(library.RasterBytes() == 20u * 20u * 8u);

    SvgInstance_t b(library.Core(), "doc");
    CHECK(b.Rasterize(20, 20).Result.Ok());
    SvgInstance_t c(library.Core(), "doc");
    const SvgRasterResult_t exhausted = c.Rasterize(20, 20);
    CHECK(exhausted.Result.Status == SvgStatus_e::LimitExceeded);
    CHECK(exhausted.Result.Message.find("budget") != std::string::npos);
    CHECK(exhausted.Raster.IsEmpty());

    // A retired raster still counts while someone (an image of the store) holds its pixels.
    std::shared_ptr<const std::vector<uint8_t>> held = a.Current().Pixels;
    a.Reset();
    CHECK(c.Rasterize(20, 20).Result.Status == SvgStatus_e::LimitExceeded);
    held.reset();
    CHECK(c.Rasterize(20, 20).Result.Ok()); // Recovered once released.

    // A resize drops the previous raster before admitting the new one; nothing is left counted after the instances go.
    CHECK(b.Rasterize(10, 10).Result.Ok());
    CHECK(library.RasterBytes() == 20u * 20u * 8u + 10u * 10u * 8u);
    a.Reset();
    b.Reset();
    c.Reset();
    CHECK(library.RasterBytes() == 0);
}

void ResourceFreeBoundary()
{
    QueueFixture_t f;
    // A file next to the test that a backend loading resources would read: none of the ways to name it is accepted.
    const char *path = "svg_source_test_resource.png";
    if (std::FILE *file = std::fopen(path, "wb"))
    {
        std::fputs("not an image", file);
        std::fclose(file);
    }
    for (const std::string &body :
         {std::string(R"~(<image href="svg_source_test_resource.png" width="10" height="10"/>)~"),
          std::string(R"~(<rect fill="url(svg_source_test_resource.png)"/>)~"),
          std::string(R"~(<style>rect{fill:url(svg_source_test_resource.png)}</style>)~"),
          std::string(R"~(<defs><linearGradient id="g" href="svg_source_test_resource.png#g"/></defs>)~")})
    {
        SvgLibrary_t library;
        const uint64_t loads = Details::SvgBackendLoadCount();
        CHECK(!library.Register("doc", Doc(body)).Ok());
        CHECK(Details::SvgBackendLoadCount() == loads);
    }
    std::remove(path);
}

} // namespace

int main()
{
    static const TestCase_t tests[] = {
        TEST_CASE(AValidNestedDocumentRegisters),
        TEST_CASE(MalformedAndUnsupportedDocumentsAreRefused),
        TEST_CASE(ErrorsHaveAPosition),
        TEST_CASE(DuplicateIdsAreRefusedAndTheSourceSurvives),
        TEST_CASE(SourceLimitsAreEnforced),
        TEST_CASE(PixelsAreStraightRgbaWithTheViewBox),
        TEST_CASE(ConversionHandlesStrideAndAlpha),
        TEST_CASE(OverridesAreIsolatedAndWinOverTheDocument),
        TEST_CASE(EmptyRulesDoNotHideTheRestOfTheSheet),
        TEST_CASE(StrokeAndInheritance),
        TEST_CASE(VisibilityHidesDescendantsAndKeepsHiddenAncestors),
        TEST_CASE(TransformsComposeInParentCoordinates),
        TEST_CASE(InvalidOverridesAreReportedAndIgnored),
        TEST_CASE(RasterLimitsAndBudget),
        TEST_CASE(ResourceFreeBoundary),
    };

    return RunTests("svg_source_test", tests);
}
