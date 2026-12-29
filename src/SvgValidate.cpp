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

// Structural validation of the SVG documents (Svg.h): a strict XML reader, the grammar of every accepted attribute and CSS declaration, and the
// canonical serialization that is the only text LunaSVG receives. It is a security boundary: nothing here searches substrings to decide what is
// safe; every construct is parsed, and what is not recognized is refused.

#include "SvgInternal.h"
#include "CharConv.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cctype>
#include <cstring>
#include <set>

namespace OverlayUi::Details
{

namespace
{

constexpr size_t kHardMaxDepth = 256; // Recursion bound, whatever SvgLimits_t says.

// Every number of a document stays within this magnitude: LunaSVG and plutovg compute in float, and huge coordinates make their loops (dashing,
// flattening) lose precision and run without end.
constexpr double kMaxMagnitude = 1e6;

// Attributes per element: the duplicate check is linear per attribute.
constexpr size_t kMaxAttributes = 64;

constexpr std::string_view kSvgNamespace   = "http://www.w3.org/2000/svg";
constexpr std::string_view kXlinkNamespace = "http://www.w3.org/1999/xlink";

bool IsSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
bool IsAlpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
bool IsDigit(char c)
{
    return c >= '0' && c <= '9';
}

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && IsSpace(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && IsSpace(text.back()))
        text.remove_suffix(1);
    return text;
}

// [A-Za-z_][A-Za-z0-9_-]*: ids and classes (safe as CSS identifiers without escape).
bool IsIdentifier(std::string_view text)
{
    if (text.empty() || !(IsAlpha(text[0]) || text[0] == '_'))
        return false;
    for (char c : text)
    {
        if (!(IsAlpha(c) || IsDigit(c) || c == '_' || c == '-'))
            return false;
    }
    return true;
}

// ----- Value grammars --------------------------------------------------------------------------------------------------------------------

// A cursor over a value.
struct Cursor_t
{
    std::string_view Text;
    size_t Pos = 0;

    bool AtEnd() const { return Pos >= Text.size(); }
    char Peek() const { return AtEnd() ? '\0' : Text[Pos]; }
    void SkipSpaces()
    {
        while (!AtEnd() && IsSpace(Text[Pos]))
            ++Pos;
    }
    // Spaces, then at most one comma, then spaces.
    void SkipSeparator()
    {
        SkipSpaces();
        if (Peek() == ',')
        {
            ++Pos;
            SkipSpaces();
        }
    }
    bool Consume(char c)
    {
        if (Peek() != c)
            return false;
        ++Pos;
        return true;
    }
    bool ConsumeWord(std::string_view word)
    {
        if (Text.substr(Pos, word.size()) != word)
            return false;
        Pos += word.size();
        return true;
    }

    // An SVG number: [+-]? (digits [. digits?] | . digits) ([eE] [+-]? digits)?
    bool Number(double *value = nullptr)
    {
        const size_t start = Pos;
        if (Peek() == '+' || Peek() == '-')
            ++Pos;
        size_t digits = 0;
        while (IsDigit(Peek()))
        {
            ++Pos;
            ++digits;
        }
        if (Peek() == '.')
        {
            ++Pos;
            while (IsDigit(Peek()))
            {
                ++Pos;
                ++digits;
            }
        }
        if (digits == 0)
        {
            Pos = start;
            return false;
        }
        if (Peek() == 'e' || Peek() == 'E')
        {
            const size_t mark = Pos;
            ++Pos;
            if (Peek() == '+' || Peek() == '-')
                ++Pos;
            size_t exponent = 0;
            while (IsDigit(Peek()))
            {
                ++Pos;
                ++exponent;
            }
            if (exponent == 0)
                Pos = mark; // "1em": the e belongs to a unit.
        }
        std::string_view text = Text.substr(start, Pos - start);
        if (text.front() == '+')
            text.remove_prefix(1);
        const std::optional<double> number = ParseDecimal(text);
        const double parsed                = number ? *number : 0.0;
        if (!number || std::fabs(parsed) > kMaxMagnitude)
        {
            Pos = start;
            return false;
        }
        if (value != nullptr)
            *value = parsed;
        return true;
    }

    // An arc flag: '0' or '1', possibly not separated from what follows.
    bool Flag()
    {
        if (Peek() != '0' && Peek() != '1')
            return false;
        ++Pos;
        return true;
    }
};

bool WholeIs(std::string_view text, const std::function<bool(Cursor_t &)> &grammar)
{
    Cursor_t cursor{Trim(text)};
    if (cursor.Text.empty())
        return false;
    if (!grammar(cursor))
        return false;
    cursor.SkipSpaces();
    return cursor.AtEnd();
}

bool IsNumber(std::string_view text)
{
    return WholeIs(text, [](Cursor_t &c) { return c.Number(); });
}

bool LengthAt(Cursor_t &c)
{
    if (!c.Number())
        return false;
    static const char *const units[] = {"px", "pt", "pc", "mm", "cm", "in", "%"};
    for (const char *unit : units)
    {
        if (c.ConsumeWord(unit))
            return true;
    }
    return !IsAlpha(c.Peek()); // "1em": a unit that is not accepted.
}

bool IsLength(std::string_view text)
{
    return WholeIs(text, LengthAt);
}

bool IsOpacity(std::string_view text)
{
    return IsNumber(text);
}

bool IsOffset(std::string_view text)
{
    return WholeIs(
        text,
        [](Cursor_t &c)
        {
            if (!c.Number())
                return false;
            c.Consume('%');
            return true;
        });
}

bool IsKeyword(std::string_view text, std::initializer_list<std::string_view> keywords)
{
    const std::string_view value = Trim(text);
    return std::find(keywords.begin(), keywords.end(), value) != keywords.end();
}

// The CSS named colors (CSS Color 3, what LunaSVG knows).
const std::set<std::string_view> &NamedColors()
{
    static const std::set<std::string_view> names = {
        "aliceblue",
        "antiquewhite",
        "aqua",
        "aquamarine",
        "azure",
        "beige",
        "bisque",
        "black",
        "blanchedalmond",
        "blue",
        "blueviolet",
        "brown",
        "burlywood",
        "cadetblue",
        "chartreuse",
        "chocolate",
        "coral",
        "cornflowerblue",
        "cornsilk",
        "crimson",
        "cyan",
        "darkblue",
        "darkcyan",
        "darkgoldenrod",
        "darkgray",
        "darkgreen",
        "darkgrey",
        "darkkhaki",
        "darkmagenta",
        "darkolivegreen",
        "darkorange",
        "darkorchid",
        "darkred",
        "darksalmon",
        "darkseagreen",
        "darkslateblue",
        "darkslategray",
        "darkslategrey",
        "darkturquoise",
        "darkviolet",
        "deeppink",
        "deepskyblue",
        "dimgray",
        "dimgrey",
        "dodgerblue",
        "firebrick",
        "floralwhite",
        "forestgreen",
        "fuchsia",
        "gainsboro",
        "ghostwhite",
        "gold",
        "goldenrod",
        "gray",
        "green",
        "greenyellow",
        "grey",
        "honeydew",
        "hotpink",
        "indianred",
        "indigo",
        "ivory",
        "khaki",
        "lavender",
        "lavenderblush",
        "lawngreen",
        "lemonchiffon",
        "lightblue",
        "lightcoral",
        "lightcyan",
        "lightgoldenrodyellow",
        "lightgray",
        "lightgreen",
        "lightgrey",
        "lightpink",
        "lightsalmon",
        "lightseagreen",
        "lightskyblue",
        "lightslategray",
        "lightslategrey",
        "lightsteelblue",
        "lightyellow",
        "lime",
        "limegreen",
        "linen",
        "magenta",
        "maroon",
        "mediumaquamarine",
        "mediumblue",
        "mediumorchid",
        "mediumpurple",
        "mediumseagreen",
        "mediumslateblue",
        "mediumspringgreen",
        "mediumturquoise",
        "mediumvioletred",
        "midnightblue",
        "mintcream",
        "mistyrose",
        "moccasin",
        "navajowhite",
        "navy",
        "oldlace",
        "olive",
        "olivedrab",
        "orange",
        "orangered",
        "orchid",
        "palegoldenrod",
        "palegreen",
        "paleturquoise",
        "palevioletred",
        "papayawhip",
        "peachpuff",
        "peru",
        "pink",
        "plum",
        "powderblue",
        "purple",
        "rebeccapurple",
        "red",
        "rosybrown",
        "royalblue",
        "saddlebrown",
        "salmon",
        "sandybrown",
        "seagreen",
        "seashell",
        "sienna",
        "silver",
        "skyblue",
        "slateblue",
        "slategray",
        "slategrey",
        "snow",
        "springgreen",
        "steelblue",
        "tan",
        "teal",
        "thistle",
        "tomato",
        "transparent",
        "turquoise",
        "violet",
        "wheat",
        "white",
        "whitesmoke",
        "yellow",
        "yellowgreen"};
    return names;
}

bool ColorAt(Cursor_t &c, bool allowCurrentColor)
{
    if (c.Consume('#'))
    {
        size_t digits = 0;
        while (std::isxdigit(static_cast<unsigned char>(c.Peek())))
        {
            ++c.Pos;
            ++digits;
        }
        return digits == 3 || digits == 4 || digits == 6 || digits == 8;
    }
    const bool rgba = c.ConsumeWord("rgba(");
    if (rgba || c.ConsumeWord("rgb("))
    {
        const int count = rgba ? 4 : 3;
        for (int i = 0; i < count; ++i)
        {
            c.SkipSpaces();
            if (i > 0)
            {
                if (!c.Consume(','))
                    return false;
                c.SkipSpaces();
            }
            if (!c.Number())
                return false;
            if (i < 3)
                c.Consume('%');
        }
        c.SkipSpaces();
        return c.Consume(')');
    }
    const size_t start = c.Pos;
    while (IsAlpha(c.Peek()))
        ++c.Pos;
    const std::string_view word = c.Text.substr(start, c.Pos - start);
    if (word.empty())
        return false;
    if (word == "currentColor")
        return allowCurrentColor;
    std::string lower(word);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
    return NamedColors().count(lower) != 0;
}

bool IsColor(std::string_view text)
{
    return WholeIs(text, [](Cursor_t &c) { return ColorAt(c, true); });
}

// url(#id): a fragment of the document, nothing else.
bool LocalUrlAt(Cursor_t &c)
{
    if (!c.ConsumeWord("url("))
        return false;
    c.SkipSpaces();
    if (!c.Consume('#'))
        return false;
    const size_t start = c.Pos;
    while (IsAlpha(c.Peek()) || IsDigit(c.Peek()) || c.Peek() == '_' || c.Peek() == '-')
        ++c.Pos;
    if (!IsIdentifier(c.Text.substr(start, c.Pos - start)))
        return false;
    c.SkipSpaces();
    return c.Consume(')');
}

bool IsPaint(std::string_view text)
{
    return WholeIs(
        text,
        [](Cursor_t &c)
        {
            if (c.ConsumeWord("none"))
                return true;
            if (c.Peek() == 'u')
            {
                if (!LocalUrlAt(c))
                    return false;
                c.SkipSpaces();
                if (c.AtEnd())
                    return true;
                return c.ConsumeWord("none") || ColorAt(c, true);
            }
            return ColorAt(c, true);
        });
}

bool IsClipPath(std::string_view text)
{
    return WholeIs(text, [](Cursor_t &c) { return c.ConsumeWord("none") || LocalUrlAt(c); });
}

// A list of numbers; `count` is set to how many.
bool IsNumberList(std::string_view text, size_t &count)
{
    count = 0;
    Cursor_t c{Trim(text)};
    while (!c.AtEnd())
    {
        if (!c.Number())
            return false;
        ++count;
        c.SkipSeparator();
    }
    return true;
}

bool IsViewBox(std::string_view text)
{
    Cursor_t c{Trim(text)};
    double values[4] = {};
    for (int i = 0; i < 4; ++i)
    {
        if (!c.Number(&values[i]))
            return false;
        c.SkipSeparator();
    }
    return c.AtEnd() && values[2] > 0.0 && values[3] > 0.0;
}

bool IsPoints(std::string_view text)
{
    size_t count = 0;
    return IsNumberList(text, count) && count % 2 == 0;
}

bool IsPreserveAspectRatio(std::string_view text)
{
    const std::string_view value = Trim(text);
    if (value == "none")
        return true;
    Cursor_t c{value};
    static const char *const aligns[] = {"xMinYMin", "xMidYMin", "xMaxYMin", "xMinYMid", "xMidYMid", "xMaxYMid", "xMinYMax", "xMidYMax", "xMaxYMax"};
    bool aligned                      = false;
    for (const char *align : aligns)
    {
        if (c.ConsumeWord(align))
        {
            aligned = true;
            break;
        }
    }
    if (!aligned)
        return false;
    c.SkipSpaces();
    if (!c.AtEnd() && !c.ConsumeWord("meet") && !c.ConsumeWord("slice"))
        return false;
    c.SkipSpaces();
    return c.AtEnd();
}

bool IsTransformList(std::string_view text)
{
    Cursor_t c{Trim(text)};
    if (c.AtEnd())
        return false;
    while (!c.AtEnd())
    {
        struct Function_t
        {
            const char *Name;
            int MinArgs;
            int MaxArgs;
        };
        static const Function_t functions[] = {{"matrix", 6, 6}, {"translate", 1, 2}, {"scale", 1, 2}, {"rotate", 1, 3}, {"skewX", 1, 1}, {"skewY", 1, 1}};
        const Function_t *found             = nullptr;
        for (const Function_t &function : functions)
        {
            if (c.ConsumeWord(function.Name))
            {
                found = &function;
                break;
            }
        }
        if (found == nullptr)
            return false;
        c.SkipSpaces();
        if (!c.Consume('('))
            return false;
        int args = 0;
        c.SkipSpaces();
        while (c.Peek() != ')')
        {
            if (!c.Number())
                return false;
            ++args;
            c.SkipSeparator();
        }
        ++c.Pos; // ')'
        if (args < found->MinArgs || args > found->MaxArgs || (found->MaxArgs == 3 && args == 2))
            return false;
        c.SkipSeparator();
    }
    return true;
}

// Path data: every command with the right number of arguments, the first one a moveto.
bool IsPathData(std::string_view text)
{
    Cursor_t c{Trim(text)};
    if (c.AtEnd())
        return true; // An empty path draws nothing (valid SVG).
    bool first = true;
    while (!c.AtEnd())
    {
        const char command = c.Peek();
        int arguments      = 0;
        switch (command)
        {
            case 'M':
            case 'm':
            case 'L':
            case 'l':
            case 'T':
            case 't': arguments = 2; break;
            case 'H':
            case 'h':
            case 'V':
            case 'v': arguments = 1; break;
            case 'C':
            case 'c': arguments = 6; break;
            case 'S':
            case 's':
            case 'Q':
            case 'q': arguments = 4; break;
            case 'A':
            case 'a': arguments = 7; break;
            case 'Z':
            case 'z': arguments = 0; break;
            default: return false;
        }
        if (first && command != 'M' && command != 'm')
            return false;
        first = false;
        ++c.Pos;
        c.SkipSpaces();
        if (arguments == 0)
            continue;
        // At least one group of arguments, then as many as follow (implicit repetition).
        bool group = true;
        for (;;)
        {
            for (int i = 0; i < arguments; ++i)
            {
                const bool isFlag = arguments == 7 && (i == 3 || i == 4);
                if (!(isFlag ? c.Flag() : c.Number()))
                {
                    if (i == 0 && !group)
                        goto nextCommand; // No further group: the next command.
                    return false;
                }
                c.SkipSeparator();
            }
            group = false;
            if (c.AtEnd() || IsAlpha(c.Peek()))
                break;
        }
    nextCommand:;
    }
    return true;
}

bool IsLocalHref(std::string_view text)
{
    const std::string_view value = Trim(text);
    return value.size() > 1 && value[0] == '#' && IsIdentifier(value.substr(1));
}

bool IsClassList(std::string_view text)
{
    Cursor_t c{Trim(text)};
    if (c.AtEnd())
        return false;
    while (!c.AtEnd())
    {
        const size_t start = c.Pos;
        while (!c.AtEnd() && !IsSpace(c.Peek()))
            ++c.Pos;
        if (!IsIdentifier(c.Text.substr(start, c.Pos - start)))
            return false;
        c.SkipSpaces();
    }
    return true;
}

// ----- Presentation properties ------------------------------------------------------------------------------------------------------------

using Validator_t = bool (*)(std::string_view);

bool IsFillRule(std::string_view v)
{
    return IsKeyword(v, {"nonzero", "evenodd"});
}
bool IsLineCap(std::string_view v)
{
    return IsKeyword(v, {"butt", "round", "square"});
}
bool IsLineJoin(std::string_view v)
{
    return IsKeyword(v, {"miter", "round", "bevel"});
}
bool IsDisplay(std::string_view v)
{
    return IsKeyword(v, {"inline", "block", "none"});
}
bool IsVisibility(std::string_view v)
{
    return IsKeyword(v, {"visible", "hidden", "collapse"});
}
bool IsNonNegativeNumber(std::string_view v)
{
    return WholeIs(
        v,
        [](Cursor_t &c)
        {
            double value = 0.0;
            return c.Number(&value) && value >= 0.0;
        });
}

const std::map<std::string_view, Validator_t> &PresentationProperties()
{
    static const std::map<std::string_view, Validator_t> properties = {
        {"fill", IsPaint},
        {"fill-opacity", IsOpacity},
        {"fill-rule", IsFillRule},
        {"stroke", IsPaint},
        {"stroke-width", IsLength},
        {"stroke-opacity", IsOpacity},
        {"stroke-linecap", IsLineCap},
        {"stroke-linejoin", IsLineJoin},
        {"stroke-miterlimit", IsNonNegativeNumber},
        {"opacity", IsOpacity},
        {"display", IsDisplay},
        {"visibility", IsVisibility},
        {"clip-path", IsClipPath},
        {"clip-rule", IsFillRule},
        {"color", IsColor},
        {"stop-color", IsColor},
        {"stop-opacity", IsOpacity},
    };
    return properties;
}

// ----- Elements -----------------------------------------------------------------------------------------------------------------------------

enum ElementKind_e
{
    Root,      // svg
    Container, // g, defs
    Shape,
    Gradient,
    Stop,
    ClipPath,
    Style,
    Metadata, // title, desc: ignored.
};

struct ElementInfo_t
{
    ElementKind_e Kind;
    std::map<std::string_view, Validator_t> Attributes; // Geometry and specific attributes.
};

const std::map<std::string_view, ElementInfo_t> &Elements()
{
    static const std::map<std::string_view, ElementInfo_t> elements = {
        {"svg",
         {Root,
          {{"x", IsLength},
           {"y", IsLength},
           {"width", IsLength},
           {"height", IsLength},
           {"viewBox", IsViewBox},
           {"preserveAspectRatio", IsPreserveAspectRatio},
           {"version", IsNumber}}}},
        {"g", {Container, {{"transform", IsTransformList}}}},
        {"defs", {Container, {}}},
        {"path", {Shape, {{"d", IsPathData}, {"transform", IsTransformList}}}},
        {"rect", {Shape, {{"x", IsLength}, {"y", IsLength}, {"width", IsLength}, {"height", IsLength}, {"rx", IsLength}, {"ry", IsLength}, {"transform", IsTransformList}}}},
        {"circle", {Shape, {{"cx", IsLength}, {"cy", IsLength}, {"r", IsLength}, {"transform", IsTransformList}}}},
        {"ellipse", {Shape, {{"cx", IsLength}, {"cy", IsLength}, {"rx", IsLength}, {"ry", IsLength}, {"transform", IsTransformList}}}},
        {"line", {Shape, {{"x1", IsLength}, {"y1", IsLength}, {"x2", IsLength}, {"y2", IsLength}, {"transform", IsTransformList}}}},
        {"polyline", {Shape, {{"points", IsPoints}, {"transform", IsTransformList}}}},
        {"polygon", {Shape, {{"points", IsPoints}, {"transform", IsTransformList}}}},
        {"linearGradient",
         {Gradient,
          {{"x1", IsLength},
           {"y1", IsLength},
           {"x2", IsLength},
           {"y2", IsLength},
           {"gradientUnits", [](std::string_view v) { return IsKeyword(v, {"userSpaceOnUse", "objectBoundingBox"}); }},
           {"gradientTransform", IsTransformList},
           {"spreadMethod", [](std::string_view v) { return IsKeyword(v, {"pad", "reflect", "repeat"}); }},
           {"href", IsLocalHref}}}},
        {"radialGradient",
         {Gradient,
          {{"cx", IsLength},
           {"cy", IsLength},
           {"r", IsLength},
           {"fx", IsLength},
           {"fy", IsLength},
           {"gradientUnits", [](std::string_view v) { return IsKeyword(v, {"userSpaceOnUse", "objectBoundingBox"}); }},
           {"gradientTransform", IsTransformList},
           {"spreadMethod", [](std::string_view v) { return IsKeyword(v, {"pad", "reflect", "repeat"}); }},
           {"href", IsLocalHref}}}},
        {"stop", {Stop, {{"offset", IsOffset}}}},
        {"clipPath", {ClipPath, {{"clipPathUnits", [](std::string_view v) { return IsKeyword(v, {"userSpaceOnUse", "objectBoundingBox"}); }}, {"transform", IsTransformList}}}},
        {"style", {Style, {{"type", [](std::string_view v) { return Trim(v) == "text/css"; }}}}},
        {"title", {Metadata, {}}},
        {"desc", {Metadata, {}}},
    };
    return elements;
}

bool CanContain(ElementKind_e parent, ElementKind_e child)
{
    if (child == Metadata)
        return parent != Style && parent != Metadata;
    switch (parent)
    {
        case Root:
        case Container: return child == Container || child == Shape || child == Gradient || child == ClipPath || child == Style;
        case Gradient: return child == Stop;
        case ClipPath: return child == Shape;
        default: return false;
    }
}

// ----- CSS -----------------------------------------------------------------------------------------------------------------------------------

struct CssError_t
{
    SvgStatus_e Status = SvgStatus_e::Ok;
    std::string Message;
};

bool CssFail(CssError_t &error, SvgStatus_e status, std::string message)
{
    error.Status  = status;
    error.Message = std::move(message);
    return false;
}

// Removes the comments; refuses the characters outside the subset (escapes, at-rules, strings, markup).
bool StripCss(std::string_view text, std::string &out, CssError_t &error)
{
    out.clear();
    for (size_t i = 0; i < text.size();)
    {
        if (text.compare(i, 2, "/*") == 0)
        {
            const size_t end = text.find("*/", i + 2);
            if (end == std::string_view::npos)
                return CssFail(error, SvgStatus_e::Malformed, "unterminated CSS comment");
            out += ' ';
            i = end + 2;
            continue;
        }
        const char c = text[i];
        if (c == '\\')
            return CssFail(error, SvgStatus_e::Unsupported, "CSS escapes are not supported");
        if (c == '@')
            return CssFail(error, SvgStatus_e::Unsupported, "CSS at-rules (@import, @font-face, @media...) are not supported");
        if (c == '"' || c == '\'')
            return CssFail(error, SvgStatus_e::Unsupported, "CSS strings are not supported");
        if (c == '<' || c == '&')
            return CssFail(error, SvgStatus_e::Unsupported, "markup inside CSS is not supported");
        if (static_cast<unsigned char>(c) >= 0x80)
            return CssFail(error, SvgStatus_e::Unsupported, "non-ASCII characters in CSS are not supported");
        out += c;
        ++i;
    }
    return true;
}

// Declarations "a: b; c: d !important" -> canonical "a:b;c:d !important". `allowImportant` false (a `style` attribute: LunaSVG reads the value of an
// inline declaration up to ';', '!important' included, and would drop it) refuses '!important'.
bool ParseDeclarations(std::string_view text, std::string &out, CssError_t &error, bool allowImportant = true)
{
    out.clear();
    size_t start = 0;
    while (start <= text.size())
    {
        size_t end = text.find(';', start);
        if (end == std::string_view::npos)
            end = text.size();
        const std::string_view declaration = Trim(text.substr(start, end - start));
        start                              = end + 1;
        if (declaration.empty())
            continue;
        const size_t colon = declaration.find(':');
        if (colon == std::string_view::npos)
            return CssFail(error, SvgStatus_e::Malformed, "CSS declaration without ':': '" + std::string(declaration) + "'");
        const std::string_view name = Trim(declaration.substr(0, colon));
        std::string_view value      = Trim(declaration.substr(colon + 1));
        bool important              = false;
        const size_t bang           = value.find('!');
        if (bang != std::string_view::npos)
        {
            if (Trim(value.substr(bang + 1)) != "important")
                return CssFail(error, SvgStatus_e::Malformed, "CSS '!' not followed by 'important' in '" + std::string(declaration) + "'");
            if (!allowImportant)
                return CssFail(error, SvgStatus_e::Unsupported, "'!important' is not supported in a style attribute (use a <style> rule)");
            important = true;
            value     = Trim(value.substr(0, bang));
        }
        const auto &properties = PresentationProperties();
        const auto property    = properties.find(name);
        if (property == properties.end())
            return CssFail(error, SvgStatus_e::Unsupported, "CSS property '" + std::string(name) + "' is not supported");
        if (value.empty() || !property->second(value))
            return CssFail(error, SvgStatus_e::Malformed, "invalid value '" + std::string(value) + "' for CSS property '" + std::string(name) + "'");
        if (!out.empty())
            out += ';';
        out.append(name).append(":").append(value);
        if (important)
            out += " !important";
    }
    return true;
}

bool ParseCompound(std::string_view text, std::string &out, CssError_t &error)
{
    Cursor_t c{text};
    if (c.Consume('*'))
        out += '*';
    else if (IsAlpha(c.Peek()))
    {
        const size_t start = c.Pos;
        while (IsAlpha(c.Peek()) || IsDigit(c.Peek()))
            ++c.Pos;
        const std::string_view type = text.substr(start, c.Pos - start);
        if (Elements().count(type) == 0)
            return CssFail(error, SvgStatus_e::Unsupported, "CSS selector names an unsupported element '" + std::string(type) + "'");
        out.append(type);
    }
    while (!c.AtEnd())
    {
        const char kind = c.Peek();
        if (kind != '#' && kind != '.')
        {
            if (kind == ':' || kind == '[' || kind == '+' || kind == '~')
                return CssFail(error, SvgStatus_e::Unsupported, "CSS selector '" + std::string(text) + "': only types, '*', '#id', '.class', ' ' and '>' are supported");
            return CssFail(error, SvgStatus_e::Malformed, "invalid CSS selector '" + std::string(text) + "'");
        }
        ++c.Pos;
        const size_t start = c.Pos;
        while (IsAlpha(c.Peek()) || IsDigit(c.Peek()) || c.Peek() == '_' || c.Peek() == '-')
            ++c.Pos;
        const std::string_view name = text.substr(start, c.Pos - start);
        if (!IsIdentifier(name))
            return CssFail(error, SvgStatus_e::Malformed, "invalid CSS selector '" + std::string(text) + "'");
        out += kind;
        out.append(name);
    }
    if (out.empty())
        return CssFail(error, SvgStatus_e::Malformed, "empty CSS selector");
    return true;
}

bool ParseSelector(std::string_view text, std::string &out, CssError_t &error)
{
    text = Trim(text);
    if (text.empty())
        return CssFail(error, SvgStatus_e::Malformed, "empty CSS selector");
    size_t i            = 0;
    bool expectCompound = true;
    while (i < text.size())
    {
        if (IsSpace(text[i]) || text[i] == '>')
        {
            bool child = false;
            while (i < text.size() && (IsSpace(text[i]) || text[i] == '>'))
            {
                if (text[i] == '>')
                {
                    if (child)
                        return CssFail(error, SvgStatus_e::Malformed, "invalid CSS selector '" + std::string(text) + "'");
                    child = true;
                }
                ++i;
            }
            if (expectCompound)
                return CssFail(error, SvgStatus_e::Malformed, "invalid CSS selector '" + std::string(text) + "'");
            out += child ? '>' : ' ';
            expectCompound = true;
            continue;
        }
        size_t end = i;
        while (end < text.size() && !IsSpace(text[end]) && text[end] != '>')
            ++end;
        std::string compound;
        if (!ParseCompound(text.substr(i, end - i), compound, error))
            return false;
        out += compound;
        expectCompound = false;
        i              = end;
    }
    if (expectCompound)
        return CssFail(error, SvgStatus_e::Malformed, "invalid CSS selector '" + std::string(text) + "'");
    return true;
}

bool ParseStyleSheet(std::string_view source, std::string &out, CssError_t &error)
{
    std::string text;
    if (!StripCss(source, text, error))
        return false;
    out.clear();
    size_t i = 0;
    for (;;)
    {
        while (i < text.size() && IsSpace(text[i]))
            ++i;
        if (i >= text.size())
            return true;
        const size_t open = text.find('{', i);
        if (open == std::string::npos)
            return CssFail(error, SvgStatus_e::Malformed, "CSS rule without '{'");
        const size_t close = text.find('}', open + 1);
        if (close == std::string::npos)
            return CssFail(error, SvgStatus_e::Malformed, "CSS rule without '}'");
        const std::string_view selectors(text.data() + i, open - i);
        const std::string_view body(text.data() + open + 1, close - open - 1);
        if (selectors.find('}') != std::string_view::npos || body.find('{') != std::string_view::npos)
            return CssFail(error, SvgStatus_e::Malformed, "unbalanced braces in CSS");

        std::string rule;
        size_t start = 0;
        for (;;)
        {
            const size_t comma = selectors.find(',', start);
            std::string selector;
            if (!ParseSelector(selectors.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start), selector, error))
                return false;
            if (!rule.empty())
                rule += ',';
            rule += selector;
            if (comma == std::string_view::npos)
                break;
            start = comma + 1;
        }
        std::string declarations;
        if (!ParseDeclarations(body, declarations, error))
            return false;
        i = close + 1;
        if (declarations.empty())
            continue; // LunaSVG stops reading a sheet at an empty rule: it changes nothing, so it is not written.
        out += rule;
        out += '{';
        out += declarations;
        out += '}';
    }
}

// ----- XML -------------------------------------------------------------------------------------------------------------------------------

class XmlReader_t
{
  public:
    XmlReader_t(std::string_view input, const SvgLimits_t &limits, SvgDocument_t &document)
        : _In(input)
        , _Limits(limits)
        , _Document(document)
        , _MaxDepth(std::min(limits.MaxDepth, kHardMaxDepth))
    {
    }

    SvgResult_t Run()
    {
        if (!_CheckEncoding())
            return _Result;
        if (_In.substr(0, 3) == "\xEF\xBB\xBF")
            _Pos = 3;
        if (!_Declaration() || !_Misc())
            return _Result;
        if (_AtEnd() || _In[_Pos] != '<')
            return _Fail(SvgStatus_e::Malformed, "expected the <svg> root element");
        if (!_Element(_Document.Root, nullptr, 1))
            return _Result;
        if (!_Misc())
            return _Result;
        if (!_AtEnd())
            return _Fail(SvgStatus_e::Malformed, "content after the root element");
        return {};
    }

  private:
    bool _AtEnd() const { return _Pos >= _In.size(); }
    bool _StartsWith(std::string_view text) const { return _In.substr(_Pos, text.size()) == text; }

    SvgResult_t _Fail(SvgStatus_e status, std::string message, size_t at = std::string_view::npos)
    {
        if (_Result.Ok())
        {
            const size_t pos = std::min(at == std::string_view::npos ? _Pos : at, _In.size());
            size_t line = 1, column = 1;
            for (size_t i = 0; i < pos; ++i)
            {
                if (_In[i] == '\n')
                {
                    ++line;
                    column = 1;
                }
                else if ((static_cast<unsigned char>(_In[i]) & 0xC0) != 0x80)
                    ++column;
            }
            _Result.Status  = status;
            _Result.Message = "line " + std::to_string(line) + ", column " + std::to_string(column) + ": " + message;
        }
        return _Result;
    }
    bool _Error(SvgStatus_e status, std::string message, size_t at = std::string_view::npos)
    {
        _Fail(status, std::move(message), at);
        return false;
    }

    // UTF-8, no NUL and no control character but tab and line breaks.
    bool _CheckEncoding()
    {
        const auto *bytes = reinterpret_cast<const unsigned char *>(_In.data());
        for (size_t i = 0; i < _In.size();)
        {
            const unsigned char c = bytes[i];
            if (c < 0x80)
            {
                if (c < 0x20 && c != '\t' && c != '\n' && c != '\r')
                    return _Error(SvgStatus_e::Malformed, "control character in the document", i);
                ++i;
                continue;
            }
            size_t length  = 0;
            uint32_t value = 0;
            if ((c & 0xE0) == 0xC0)
            {
                length = 2;
                value  = c & 0x1F;
            }
            else if ((c & 0xF0) == 0xE0)
            {
                length = 3;
                value  = c & 0x0F;
            }
            else if ((c & 0xF8) == 0xF0)
            {
                length = 4;
                value  = c & 0x07;
            }
            else
                return _Error(SvgStatus_e::Malformed, "invalid UTF-8", i);
            if (i + length > _In.size())
                return _Error(SvgStatus_e::Malformed, "invalid UTF-8", i);
            for (size_t k = 1; k < length; ++k)
            {
                if ((bytes[i + k] & 0xC0) != 0x80)
                    return _Error(SvgStatus_e::Malformed, "invalid UTF-8", i);
                value = (value << 6) | (bytes[i + k] & 0x3F);
            }
            const uint32_t minimum = length == 2 ? 0x80 : length == 3 ? 0x800 : 0x10000;
            if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF))
                return _Error(SvgStatus_e::Malformed, "invalid UTF-8", i);
            i += length;
        }
        return true;
    }

    void _SkipSpaces()
    {
        while (!_AtEnd() && IsSpace(_In[_Pos]))
            ++_Pos;
    }

    bool _Name(std::string &name)
    {
        const size_t start = _Pos;
        if (_AtEnd() || !(IsAlpha(_In[_Pos]) || _In[_Pos] == '_' || _In[_Pos] == ':'))
            return _Error(SvgStatus_e::Malformed, "expected a name");
        while (!_AtEnd() && (IsAlpha(_In[_Pos]) || IsDigit(_In[_Pos]) || _In[_Pos] == '_' || _In[_Pos] == ':' || _In[_Pos] == '-' || _In[_Pos] == '.'))
            ++_Pos;
        name.assign(_In.substr(start, _Pos - start));
        return true;
    }

    // <?xml version="1.0" encoding="UTF-8" standalone="yes"?> at the very start, nothing else.
    bool _Declaration()
    {
        if (!_StartsWith("<?xml") || _Pos + 5 >= _In.size() || !IsSpace(_In[_Pos + 5]))
            return true;
        _Pos += 5;
        for (;;)
        {
            _SkipSpaces();
            if (_StartsWith("?>"))
            {
                _Pos += 2;
                return true;
            }
            std::string name, value;
            const size_t at = _Pos;
            if (!_Name(name) || !_AttributeValue(value))
                return false;
            if (name == "encoding")
            {
                std::string lower = value;
                std::transform(lower.begin(), lower.end(), lower.begin(), [](char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); });
                if (lower != "utf-8")
                    return _Error(SvgStatus_e::Unsupported, "only the UTF-8 encoding is supported", at);
            }
            else if (name != "version" && name != "standalone")
                return _Error(SvgStatus_e::Malformed, "invalid XML declaration", at);
        }
    }

    // Spaces and comments; refuses DOCTYPE and processing instructions.
    bool _Misc()
    {
        for (;;)
        {
            _SkipSpaces();
            if (_StartsWith("<!--"))
            {
                if (!_Comment())
                    return false;
                continue;
            }
            if (_StartsWith("<!DOCTYPE") || _StartsWith("<!doctype"))
                return _Error(SvgStatus_e::Unsupported, "DOCTYPE (and so entity declarations) is not supported");
            if (_StartsWith("<?"))
                return _Error(SvgStatus_e::Unsupported, "processing instructions are not supported");
            if (_StartsWith("<!"))
                return _Error(SvgStatus_e::Malformed, "unexpected markup declaration");
            return true;
        }
    }

    bool _Comment()
    {
        const size_t end = _In.find("--", _Pos + 4);
        if (end == std::string_view::npos)
            return _Error(SvgStatus_e::Malformed, "unterminated comment");
        if (_In.substr(end, 3) != "-->")
            return _Error(SvgStatus_e::Malformed, "'--' inside a comment", end);
        _Pos = end + 3;
        return true;
    }

    // Decodes the references of `raw` (the five predefined entities and character references).
    bool _Decode(std::string_view raw, size_t at, std::string &out)
    {
        out.clear();
        for (size_t i = 0; i < raw.size();)
        {
            if (raw[i] != '&')
            {
                out += raw[i++];
                continue;
            }
            const size_t end = raw.find(';', i);
            if (end == std::string_view::npos)
                return _Error(SvgStatus_e::Malformed, "'&' without ';'", at + i);
            const std::string_view entity = raw.substr(i + 1, end - i - 1);
            if (entity == "lt")
                out += '<';
            else if (entity == "gt")
                out += '>';
            else if (entity == "amp")
                out += '&';
            else if (entity == "quot")
                out += '"';
            else if (entity == "apos")
                out += '\'';
            else if (!entity.empty() && entity[0] == '#')
            {
                const bool hex                = entity.size() > 1 && entity[1] == 'x';
                const std::string_view digits = entity.substr(hex ? 2 : 1);
                uint32_t value                = 0;
                const auto result             = std::from_chars(digits.data(), digits.data() + digits.size(), value, hex ? 16 : 10);
                if (digits.empty() || result.ec != std::errc() || result.ptr != digits.data() + digits.size() || value == 0 || value > 0x10FFFF ||
                    (value >= 0xD800 && value <= 0xDFFF) || (value < 0x20 && value != '\t' && value != '\n' && value != '\r'))
                    return _Error(SvgStatus_e::Malformed, "invalid character reference '&" + std::string(entity) + ";'", at + i);
                if (value < 0x80)
                    out += static_cast<char>(value);
                else if (value < 0x800)
                {
                    out += static_cast<char>(0xC0 | (value >> 6));
                    out += static_cast<char>(0x80 | (value & 0x3F));
                }
                else if (value < 0x10000)
                {
                    out += static_cast<char>(0xE0 | (value >> 12));
                    out += static_cast<char>(0x80 | ((value >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (value & 0x3F));
                }
                else
                {
                    out += static_cast<char>(0xF0 | (value >> 18));
                    out += static_cast<char>(0x80 | ((value >> 12) & 0x3F));
                    out += static_cast<char>(0x80 | ((value >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (value & 0x3F));
                }
            }
            else
                return _Error(SvgStatus_e::Unsupported, "entity '&" + std::string(entity) + ";' is not supported (only the predefined XML entities)", at + i);
            i = end + 1;
        }
        return true;
    }

    bool _AttributeValue(std::string &value)
    {
        _SkipSpaces();
        if (_AtEnd() || _In[_Pos] != '=')
            return _Error(SvgStatus_e::Malformed, "expected '='");
        ++_Pos;
        _SkipSpaces();
        if (_AtEnd() || (_In[_Pos] != '"' && _In[_Pos] != '\''))
            return _Error(SvgStatus_e::Malformed, "expected a quoted value");
        const char quote = _In[_Pos++];
        const size_t end = _In.find(quote, _Pos);
        if (end == std::string_view::npos)
            return _Error(SvgStatus_e::Malformed, "unterminated attribute value");
        const std::string_view raw = _In.substr(_Pos, end - _Pos);
        if (raw.find('<') != std::string_view::npos)
            return _Error(SvgStatus_e::Malformed, "'<' in an attribute value");
        if (!_Decode(raw, _Pos, value))
            return false;
        _Pos = end + 1;
        return true;
    }

    bool _ValidateAttributes(SvgNode_t &node, const ElementInfo_t &info, const std::vector<std::pair<std::string, size_t>> &positions, bool isRoot)
    {
        std::vector<std::pair<std::string, std::string>> kept;
        for (size_t i = 0; i < node.Attributes.size(); ++i)
        {
            const std::string &name = node.Attributes[i].first;
            std::string &value      = node.Attributes[i].second;
            const size_t at         = positions[i].second;
            if (info.Kind == Metadata)
                continue; // Ignored elements: their attributes are dropped.
            if (name == "xmlns")
            {
                if (!isRoot || value != kSvgNamespace)
                    return _Error(SvgStatus_e::Unsupported, "only the SVG namespace is supported", at);
                continue;
            }
            if (name == "xmlns:xlink")
            {
                if (!isRoot || value != kXlinkNamespace)
                    return _Error(SvgStatus_e::Unsupported, "only the XLink namespace may be declared", at);
                continue;
            }
            std::string attribute = name == "xlink:href" ? std::string("href") : name;
            if (attribute == "id")
            {
                if (!IsIdentifier(value))
                    return _Error(SvgStatus_e::Malformed, "invalid id '" + value + "': ids must match [A-Za-z_][A-Za-z0-9_-]*", at);
                if (!_Document.Ids.emplace(value, node.Name).second)
                    return _Error(SvgStatus_e::DuplicateId, "duplicate id '" + value + "'", at);
            }
            else if (attribute == "class")
            {
                if (!IsClassList(value))
                    return _Error(SvgStatus_e::Malformed, "invalid class list '" + value + "'", at);
            }
            else if (attribute == "style")
            {
                if (info.Kind == Style)
                    return _Error(SvgStatus_e::Unsupported, "attribute 'style' is not supported on <style>", at);
                std::string stripped, canonical;
                CssError_t error;
                if (!StripCss(value, stripped, error) || !ParseDeclarations(stripped, canonical, error, false))
                    return _Error(error.Status, "style attribute: " + error.Message, at);
                value = canonical;
                if (value.empty())
                    continue;
            }
            else
            {
                Validator_t validator = nullptr;
                const auto specific   = info.Attributes.find(attribute);
                if (specific != info.Attributes.end())
                    validator = specific->second;
                else if (info.Kind != Style)
                {
                    const auto presentation = PresentationProperties().find(attribute);
                    if (presentation != PresentationProperties().end())
                        validator = presentation->second;
                }
                if (validator == nullptr)
                    return _Error(SvgStatus_e::Unsupported, "attribute '" + name + "' is not supported on <" + node.Name + ">", at);
                if (!validator(value))
                    return _Error(SvgStatus_e::Malformed, "invalid value '" + value + "' for attribute '" + name + "'", at);
            }
            kept.emplace_back(std::move(attribute), Trim(value));
        }
        node.Attributes = std::move(kept);
        return true;
    }

    bool _Element(SvgNode_t &node, const ElementInfo_t *parent, size_t depth)
    {
        const size_t start = _Pos;
        ++_Pos; // '<'
        if (!_Name(node.Name))
            return false;
        const auto &elements = Elements();
        const auto found     = elements.find(node.Name);
        if (found == elements.end())
            return _Error(SvgStatus_e::Unsupported, "element <" + node.Name + "> is not supported", start);
        const ElementInfo_t &info = found->second;
        if (parent == nullptr ? info.Kind != Root : (info.Kind == Root || !CanContain(parent->Kind, info.Kind)))
            return _Error(SvgStatus_e::Unsupported, parent == nullptr ? "the root element must be <svg>" : "element <" + node.Name + "> is not allowed here", start);
        if (depth > _MaxDepth)
            return _Error(SvgStatus_e::LimitExceeded, "too deeply nested (limit " + std::to_string(_MaxDepth) + ")", start);
        if (++_Document.Elements > _Limits.MaxElements)
            return _Error(SvgStatus_e::LimitExceeded, "too many elements (limit " + std::to_string(_Limits.MaxElements) + ")", start);

        // Attributes.
        std::vector<std::pair<std::string, size_t>> positions;
        for (;;)
        {
            const size_t before = _Pos;
            _SkipSpaces();
            if (_AtEnd())
                return _Error(SvgStatus_e::Malformed, "unterminated start tag", start);
            if (_In[_Pos] == '>' || _StartsWith("/>"))
                break;
            if (_Pos == before)
                return _Error(SvgStatus_e::Malformed, "expected a space between attributes");
            const size_t at = _Pos;
            std::string name, value;
            if (!_Name(name) || !_AttributeValue(value))
                return false;
            if (positions.size() >= kMaxAttributes)
                return _Error(SvgStatus_e::LimitExceeded, "too many attributes on <" + node.Name + "> (limit " + std::to_string(kMaxAttributes) + ")", at);
            for (const auto &existing : positions)
            {
                if (existing.first == name)
                    return _Error(SvgStatus_e::Malformed, "duplicate attribute '" + name + "'", at);
            }
            positions.emplace_back(name, at);
            node.Attributes.emplace_back(std::move(name), std::move(value));
        }
        if (!_ValidateAttributes(node, info, positions, parent == nullptr))
            return false;

        if (_StartsWith("/>"))
        {
            _Pos += 2;
            return true;
        }
        ++_Pos; // '>'

        // Content.
        std::string text;
        for (;;)
        {
            if (_AtEnd())
                return _Error(SvgStatus_e::Malformed, "<" + node.Name + "> is not closed", start);
            if (_In[_Pos] != '<')
            {
                const size_t end           = std::min(_In.find('<', _Pos), _In.size());
                const std::string_view raw = _In.substr(_Pos, end - _Pos);
                std::string decoded;
                if (!_Decode(raw, _Pos, decoded))
                    return false;
                if (info.Kind == Style)
                    text += decoded;
                else if (info.Kind != Metadata && !Trim(decoded).empty())
                    return _Error(SvgStatus_e::Unsupported, "text content is not supported in <" + node.Name + ">");
                _Pos = end;
                continue;
            }
            if (_StartsWith("<!--"))
            {
                if (!_Comment())
                    return false;
                continue;
            }
            if (_StartsWith("<![CDATA["))
            {
                if (info.Kind != Style && info.Kind != Metadata)
                    return _Error(SvgStatus_e::Unsupported, "CDATA is only supported inside <style>");
                const size_t end = _In.find("]]>", _Pos + 9);
                if (end == std::string_view::npos)
                    return _Error(SvgStatus_e::Malformed, "unterminated CDATA section");
                if (info.Kind == Style)
                    text.append(_In.substr(_Pos + 9, end - _Pos - 9));
                _Pos = end + 3;
                continue;
            }
            if (_StartsWith("</"))
            {
                _Pos += 2;
                std::string name;
                if (!_Name(name))
                    return false;
                if (name != node.Name)
                    return _Error(SvgStatus_e::Malformed, "</" + name + "> closes <" + node.Name + ">");
                _SkipSpaces();
                if (_AtEnd() || _In[_Pos] != '>')
                    return _Error(SvgStatus_e::Malformed, "expected '>'");
                ++_Pos;
                break;
            }
            if (_StartsWith("<?"))
                return _Error(SvgStatus_e::Unsupported, "processing instructions are not supported");
            if (_StartsWith("<!"))
                return _Error(SvgStatus_e::Unsupported, "markup declarations are not supported");
            SvgNode_t child;
            if (!_Element(child, &info, depth + 1))
                return false;
            if (child.Name != "title" && child.Name != "desc")
                node.Children.push_back(std::move(child));
        }

        if (info.Kind == Style)
        {
            CssError_t error;
            if (!ParseStyleSheet(text, node.Css, error))
                return _Error(error.Status, "<style>: " + error.Message, start);
        }
        return true;
    }

    std::string_view _In;
    size_t _Pos = 0;
    const SvgLimits_t &_Limits;
    SvgDocument_t &_Document;
    size_t _MaxDepth;
    SvgResult_t _Result;
};

void Escape(std::string_view text, std::string &out)
{
    for (char c : text)
    {
        switch (c)
        {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default: out += c; break;
        }
    }
}

void Write(const SvgNode_t &node, bool isRoot, const std::map<std::string, std::string, std::less<>> &transforms, std::string &out)
{
    out += '<';
    out += node.Name;
    if (isRoot)
    {
        out += " xmlns=\"";
        out.append(kSvgNamespace);
        out += '"';
    }
    const std::string *id     = node.Find("id");
    const std::string *prefix = nullptr;
    if (id != nullptr)
    {
        const auto found = transforms.find(*id);
        if (found != transforms.end())
            prefix = &found->second;
    }
    bool transformWritten = false;
    for (const auto &attribute : node.Attributes)
    {
        out += ' ';
        out += attribute.first;
        out += "=\"";
        if (prefix != nullptr && attribute.first == "transform")
        {
            Escape(*prefix + " " + attribute.second, out);
            transformWritten = true;
        }
        else
            Escape(attribute.second, out);
        out += '"';
    }
    if (prefix != nullptr && !transformWritten)
    {
        out += " transform=\"";
        Escape(*prefix, out);
        out += '"';
    }
    if (node.Children.empty() && node.Css.empty())
    {
        out += "/>";
        return;
    }
    out += '>';
    out += node.Css; // Canonical CSS has no '<' and no '&' (StripCss).
    for (const SvgNode_t &child : node.Children)
        Write(child, false, transforms, out);
    out += "</";
    out += node.Name;
    out += '>';
}

} // namespace

const std::string *SvgNode_t::Find(std::string_view attribute) const
{
    for (const auto &entry : Attributes)
    {
        if (entry.first == attribute)
            return &entry.second;
    }
    return nullptr;
}

SvgResult_t ParseSvgDocument(std::string_view bytes, const SvgLimits_t &limits, SvgDocument_t &document)
{
    document = SvgDocument_t();
    try
    {
        XmlReader_t reader(bytes, limits, document);
        SvgResult_t result = reader.Run();
        if (!result.Ok())
            document = SvgDocument_t();
        return result;
    }
    catch (const std::exception &e)
    {
        document = SvgDocument_t();
        return {SvgStatus_e::LimitExceeded, std::string("out of memory while reading the document: ") + e.what()};
    }
}

std::string SerializeSvg(const SvgNode_t &root, const std::map<std::string, std::string, std::less<>> &transforms)
{
    std::string out;
    Write(root, true, transforms, out);
    return out;
}

std::string FormatSvgNumber(double value)
{
    if (!std::isfinite(value))
        return "0";
    return FormatGeneral(value, 9);
}

bool IsTransformableSvgElement(std::string_view name)
{
    const auto &elements = Elements();
    const auto found     = elements.find(name);
    return found != elements.end() && found->second.Attributes.count("transform") != 0;
}

} // namespace OverlayUi::Details
