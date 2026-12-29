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

#include <OverlayUi/Style.h>

#include <OverlayUi/Log.h>
#include <OverlayUi/UiQueue.h>

#include "Json.h"
#include "Names.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <locale>
#include <sstream>
#include <unordered_map>

namespace OverlayUi
{

namespace
{

// ----- The declarations that exist ------------------------------------------------------------------------------------------------------

struct ColorInfo_t
{
    const char *Name;
    ImGuiCol Index;
};

// Every color of ImGuiCol_ (a static_assert below catches a version of ImGui that adds one).
constexpr ColorInfo_t kColors[] = {
    {"Text", ImGuiCol_Text},
    {"TextDisabled", ImGuiCol_TextDisabled},
    {"WindowBg", ImGuiCol_WindowBg},
    {"ChildBg", ImGuiCol_ChildBg},
    {"PopupBg", ImGuiCol_PopupBg},
    {"Border", ImGuiCol_Border},
    {"BorderShadow", ImGuiCol_BorderShadow},
    {"FrameBg", ImGuiCol_FrameBg},
    {"FrameBgHovered", ImGuiCol_FrameBgHovered},
    {"FrameBgActive", ImGuiCol_FrameBgActive},
    {"TitleBg", ImGuiCol_TitleBg},
    {"TitleBgActive", ImGuiCol_TitleBgActive},
    {"TitleBgCollapsed", ImGuiCol_TitleBgCollapsed},
    {"MenuBarBg", ImGuiCol_MenuBarBg},
    {"ScrollbarBg", ImGuiCol_ScrollbarBg},
    {"ScrollbarGrab", ImGuiCol_ScrollbarGrab},
    {"ScrollbarGrabHovered", ImGuiCol_ScrollbarGrabHovered},
    {"ScrollbarGrabActive", ImGuiCol_ScrollbarGrabActive},
    {"CheckMark", ImGuiCol_CheckMark},
    {"CheckboxSelectedBg", ImGuiCol_CheckboxSelectedBg},
    {"SliderGrab", ImGuiCol_SliderGrab},
    {"SliderGrabActive", ImGuiCol_SliderGrabActive},
    {"Button", ImGuiCol_Button},
    {"ButtonHovered", ImGuiCol_ButtonHovered},
    {"ButtonActive", ImGuiCol_ButtonActive},
    {"Header", ImGuiCol_Header},
    {"HeaderHovered", ImGuiCol_HeaderHovered},
    {"HeaderActive", ImGuiCol_HeaderActive},
    {"Separator", ImGuiCol_Separator},
    {"SeparatorHovered", ImGuiCol_SeparatorHovered},
    {"SeparatorActive", ImGuiCol_SeparatorActive},
    {"ResizeGrip", ImGuiCol_ResizeGrip},
    {"ResizeGripHovered", ImGuiCol_ResizeGripHovered},
    {"ResizeGripActive", ImGuiCol_ResizeGripActive},
    {"InputTextCursor", ImGuiCol_InputTextCursor},
    {"TabHovered", ImGuiCol_TabHovered},
    {"Tab", ImGuiCol_Tab},
    {"TabSelected", ImGuiCol_TabSelected},
    {"TabSelectedOverline", ImGuiCol_TabSelectedOverline},
    {"TabDimmed", ImGuiCol_TabDimmed},
    {"TabDimmedSelected", ImGuiCol_TabDimmedSelected},
    {"TabDimmedSelectedOverline", ImGuiCol_TabDimmedSelectedOverline},
    {"PlotLines", ImGuiCol_PlotLines},
    {"PlotLinesHovered", ImGuiCol_PlotLinesHovered},
    {"PlotHistogram", ImGuiCol_PlotHistogram},
    {"PlotHistogramHovered", ImGuiCol_PlotHistogramHovered},
    {"TableHeaderBg", ImGuiCol_TableHeaderBg},
    {"TableBorderStrong", ImGuiCol_TableBorderStrong},
    {"TableBorderLight", ImGuiCol_TableBorderLight},
    {"TableRowBg", ImGuiCol_TableRowBg},
    {"TableRowBgAlt", ImGuiCol_TableRowBgAlt},
    {"TextLink", ImGuiCol_TextLink},
    {"TextSelectedBg", ImGuiCol_TextSelectedBg},
    {"TreeLines", ImGuiCol_TreeLines},
    {"DragDropTarget", ImGuiCol_DragDropTarget},
    {"DragDropTargetBg", ImGuiCol_DragDropTargetBg},
    {"UnsavedMarker", ImGuiCol_UnsavedMarker},
    {"NavCursor", ImGuiCol_NavCursor},
    {"NavWindowingHighlight", ImGuiCol_NavWindowingHighlight},
    {"NavWindowingDimBg", ImGuiCol_NavWindowingDimBg},
    {"ModalWindowDimBg", ImGuiCol_ModalWindowDimBg},
};

static_assert(std::size(kColors) == ImGuiCol_COUNT, "ImGuiCol_ changed: update kColors in Style.cpp");

enum class Range_e
{
    Size,     // >= 0
    Unit,     // 0 to 1
    AtLeast1, // >= 1
    Any,      // any finite number
};

struct VarInfo_t
{
    const char *Name;
    ImGuiStyleVar Index;
    bool IsVec2;
    Range_e Range;
};

// Every variable of ImGuiStyleVar_ except Alpha (the `Opacity` declaration multiplies it).
constexpr VarInfo_t kVars[] = {
    {"DisabledAlpha", ImGuiStyleVar_DisabledAlpha, false, Range_e::Unit},
    {"WindowPadding", ImGuiStyleVar_WindowPadding, true, Range_e::Size},
    {"WindowRounding", ImGuiStyleVar_WindowRounding, false, Range_e::Size},
    {"WindowBorderSize", ImGuiStyleVar_WindowBorderSize, false, Range_e::Size},
    {"WindowMinSize", ImGuiStyleVar_WindowMinSize, true, Range_e::AtLeast1},
    {"WindowTitleAlign", ImGuiStyleVar_WindowTitleAlign, true, Range_e::Unit},
    {"ChildRounding", ImGuiStyleVar_ChildRounding, false, Range_e::Size},
    {"ChildBorderSize", ImGuiStyleVar_ChildBorderSize, false, Range_e::Size},
    {"PopupRounding", ImGuiStyleVar_PopupRounding, false, Range_e::Size},
    {"PopupBorderSize", ImGuiStyleVar_PopupBorderSize, false, Range_e::Size},
    {"FramePadding", ImGuiStyleVar_FramePadding, true, Range_e::Size},
    {"FrameRounding", ImGuiStyleVar_FrameRounding, false, Range_e::Size},
    {"FrameBorderSize", ImGuiStyleVar_FrameBorderSize, false, Range_e::Size},
    {"ItemSpacing", ImGuiStyleVar_ItemSpacing, true, Range_e::Size},
    {"ItemInnerSpacing", ImGuiStyleVar_ItemInnerSpacing, true, Range_e::Size},
    {"IndentSpacing", ImGuiStyleVar_IndentSpacing, false, Range_e::Size},
    {"CellPadding", ImGuiStyleVar_CellPadding, true, Range_e::Size},
    {"ScrollbarSize", ImGuiStyleVar_ScrollbarSize, false, Range_e::Size},
    {"ScrollbarRounding", ImGuiStyleVar_ScrollbarRounding, false, Range_e::Size},
    {"ScrollbarPadding", ImGuiStyleVar_ScrollbarPadding, false, Range_e::Size},
    {"GrabMinSize", ImGuiStyleVar_GrabMinSize, false, Range_e::Size},
    {"GrabRounding", ImGuiStyleVar_GrabRounding, false, Range_e::Size},
    {"ImageRounding", ImGuiStyleVar_ImageRounding, false, Range_e::Size},
    {"ImageBorderSize", ImGuiStyleVar_ImageBorderSize, false, Range_e::Size},
    {"TabRounding", ImGuiStyleVar_TabRounding, false, Range_e::Size},
    {"TabBorderSize", ImGuiStyleVar_TabBorderSize, false, Range_e::Size},
    {"TabMinWidthBase", ImGuiStyleVar_TabMinWidthBase, false, Range_e::Size},
    {"TabMinWidthShrink", ImGuiStyleVar_TabMinWidthShrink, false, Range_e::Size},
    {"TabBarBorderSize", ImGuiStyleVar_TabBarBorderSize, false, Range_e::Size},
    {"TabBarOverlineSize", ImGuiStyleVar_TabBarOverlineSize, false, Range_e::Size},
    {"TableAngledHeadersAngle", ImGuiStyleVar_TableAngledHeadersAngle, false, Range_e::Any},
    {"TableAngledHeadersTextAlign", ImGuiStyleVar_TableAngledHeadersTextAlign, true, Range_e::Unit},
    {"TreeLinesSize", ImGuiStyleVar_TreeLinesSize, false, Range_e::Size},
    {"TreeLinesRounding", ImGuiStyleVar_TreeLinesRounding, false, Range_e::Size},
    {"MenuItemRounding", ImGuiStyleVar_MenuItemRounding, false, Range_e::Size},
    {"SelectableRounding", ImGuiStyleVar_SelectableRounding, false, Range_e::Size},
    {"DragDropTargetRounding", ImGuiStyleVar_DragDropTargetRounding, false, Range_e::Size},
    {"ButtonTextAlign", ImGuiStyleVar_ButtonTextAlign, true, Range_e::Unit},
    {"SelectableTextAlign", ImGuiStyleVar_SelectableTextAlign, true, Range_e::Unit},
    {"SeparatorSize", ImGuiStyleVar_SeparatorSize, false, Range_e::Size},
    {"SeparatorTextBorderSize", ImGuiStyleVar_SeparatorTextBorderSize, false, Range_e::Size},
    {"SeparatorTextAlign", ImGuiStyleVar_SeparatorTextAlign, true, Range_e::Unit},
    {"SeparatorTextPadding", ImGuiStyleVar_SeparatorTextPadding, true, Range_e::Size},
};

static_assert(std::size(kVars) + 1 == ImGuiStyleVar_COUNT, "ImGuiStyleVar_ changed: update kVars in Style.cpp");

enum class Declaration_e
{
    Color,
    Var,
    Opacity,
    Font,
    FontSize,
};

struct Declaration_t
{
    Declaration_e Kind = Declaration_e::Color;
    int Index          = 0; // Position in kColors or kVars.
};

const std::unordered_map<std::string_view, Declaration_t> &Declarations()
{
    static const std::unordered_map<std::string_view, Declaration_t> declarations = []
    {
        std::unordered_map<std::string_view, Declaration_t> map;
        for (size_t i = 0; i < std::size(kColors); ++i)
            map.emplace(kColors[i].Name, Declaration_t{Declaration_e::Color, static_cast<int>(i)});
        for (size_t i = 0; i < std::size(kVars); ++i)
            map.emplace(kVars[i].Name, Declaration_t{Declaration_e::Var, static_cast<int>(i)});
        map.emplace("Opacity", Declaration_t{Declaration_e::Opacity, 0});
        map.emplace("Font", Declaration_t{Declaration_e::Font, 0});
        map.emplace("FontSize", Declaration_t{Declaration_e::FontSize, 0});
        return map;
    }();
    return declarations;
}

const char *ColorName(ImGuiCol index)
{
    for (const ColorInfo_t &info : kColors)
    {
        if (info.Index == index)
            return info.Name;
    }
    return "?";
}

const VarInfo_t *FindVarInfo(ImGuiStyleVar index)
{
    for (const VarInfo_t &info : kVars)
    {
        if (info.Index == index)
            return &info;
    }
    return nullptr;
}

// ----- Small helpers -------------------------------------------------------------------------------------------------------------------

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\n' || text.front() == '\r'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\n' || text.back() == '\r'))
        text.remove_suffix(1);
    return text;
}

std::string Lower(std::string_view text)
{
    std::string result(text);
    for (char &c : result)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return result;
}

// A number written the way JSON writes it ("12", "0.5", "-3", "1e2"), whatever the locale of the process.
bool ParseNumber(std::string_view text, double &value)
{
    text = Trim(text);
    if (text.empty())
        return false;
    for (const char c : text)
    {
        const bool allowed = (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E';
        if (!allowed)
            return false;
    }

    std::istringstream stream{std::string(text)};
    stream.imbue(std::locale::classic());
    double parsed = 0.0;
    stream >> parsed;
    if (stream.fail() || !stream.eof() || !std::isfinite(parsed))
        return false;
    value = parsed;
    return true;
}

bool HexDigit(char c, int &value)
{
    if (c >= '0' && c <= '9')
        value = c - '0';
    else if (c >= 'a' && c <= 'f')
        value = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F')
        value = c - 'A' + 10;
    else
        return false;
    return true;
}

// A float as the double that reads back as what was written ("0.8", not 0.800000011920929).
double RoundForJson(float value)
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.7g", static_cast<double>(value));
    return std::strtod(buffer, nullptr);
}

bool IsClassChar(char c)
{
    return Details::IsNameChar(c) || c == '-';
}

bool HasClass(std::string_view classes, std::string_view wanted)
{
    size_t position = 0;
    while (position < classes.size())
    {
        while (position < classes.size() && (classes[position] == ' ' || classes[position] == '\t'))
            ++position;
        const size_t start = position;
        while (position < classes.size() && classes[position] != ' ' && classes[position] != '\t')
            ++position;
        if (position > start && classes.substr(start, position - start) == wanted)
            return true;
    }
    return false;
}

std::atomic<uint64_t> g_NextSheetId{1};

std::string KindMessage(const char *expected, const DocValue_t &value)
{
    return std::string("expected ") + expected + ", got " + (value.IsString() ? "the String \"" + value.GetString() + "\"" : std::string("a ") + ToString(value.Kind()));
}

const char *RangeText(Range_e range)
{
    switch (range)
    {
        case Range_e::Size: return "0 or more";
        case Range_e::Unit: return "between 0 and 1";
        case Range_e::AtLeast1: return "1 or more";
        case Range_e::Any: return "any number";
    }
    return "";
}

bool InRange(Range_e range, double value)
{
    switch (range)
    {
        case Range_e::Size: return value >= 0.0;
        case Range_e::Unit: return value >= 0.0 && value <= 1.0;
        case Range_e::AtLeast1: return value >= 1.0;
        case Range_e::Any: return true;
    }
    return false;
}

template <typename T, typename Predicate>
T *FindEntry(std::vector<T> &entries, Predicate predicate)
{
    for (T &entry : entries)
    {
        if (predicate(entry))
            return &entry;
    }
    return nullptr;
}

void SetColor(Style_t &style, ImGuiCol index, const ImVec4 &value)
{
    if (StyleColor_t *entry = FindEntry(style.Colors, [index](const StyleColor_t &item) { return item.Index == index; }))
        entry->Value = value;
    else
        style.Colors.push_back(StyleColor_t{index, value});
}

void SetVar(Style_t &style, const StyleVar_t &value)
{
    if (StyleVar_t *entry = FindEntry(style.Vars, [&value](const StyleVar_t &item) { return item.Index == value.Index; }))
        *entry = value;
    else
        style.Vars.push_back(value);
}

} // namespace

// ----- Colors ------------------------------------------------------------------------------------------------------------------------------

bool TryParseColor(std::string_view text, ImVec4 &color)
{
    text = Trim(text);
    if (text.empty())
        return false;

    if (text.front() == '#')
    {
        const std::string_view digits = text.substr(1);
        if (digits.size() != 3 && digits.size() != 4 && digits.size() != 6 && digits.size() != 8)
            return false;

        int values[8] = {};
        for (size_t i = 0; i < digits.size(); ++i)
        {
            if (!HexDigit(digits[i], values[i]))
                return false;
        }

        int channels[4] = {0, 0, 0, 255};
        if (digits.size() <= 4)
        {
            for (size_t i = 0; i < digits.size(); ++i)
                channels[i] = values[i] * 17;
        }
        else
        {
            for (size_t i = 0; i < digits.size() / 2; ++i)
                channels[i] = values[i * 2] * 16 + values[i * 2 + 1];
        }

        color = ImVec4(channels[0] / 255.0f, channels[1] / 255.0f, channels[2] / 255.0f, channels[3] / 255.0f);
        return true;
    }

    const std::string lowered = Lower(text);
    if (lowered == "transparent")
    {
        color = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
        return true;
    }

    const bool isRgba = lowered.rfind("rgba(", 0) == 0;
    const bool isRgb  = lowered.rfind("rgb(", 0) == 0;
    if ((!isRgb && !isRgba) || lowered.back() != ')')
        return false;

    const size_t open                = lowered.find('(');
    const std::string_view arguments = std::string_view(lowered).substr(open + 1, lowered.size() - open - 2);

    std::vector<double> numbers;
    size_t start = 0;
    while (true)
    {
        const size_t comma = arguments.find(',', start);
        double number      = 0.0;
        if (!ParseNumber(arguments.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start), number))
            return false;
        numbers.push_back(number);
        if (comma == std::string_view::npos)
            break;
        start = comma + 1;
    }

    if (numbers.size() != (isRgba ? 4u : 3u))
        return false;
    for (size_t i = 0; i < 3; ++i)
    {
        if (numbers[i] < 0.0 || numbers[i] > 255.0)
            return false;
    }
    const double alpha = isRgba ? numbers[3] : 1.0;
    if (alpha < 0.0 || alpha > 1.0)
        return false;

    color = ImVec4(static_cast<float>(numbers[0] / 255.0), static_cast<float>(numbers[1] / 255.0), static_cast<float>(numbers[2] / 255.0), static_cast<float>(alpha));
    return true;
}

std::string FormatColor(const ImVec4 &color)
{
    const auto byte = [](float value)
    {
        const float clamped = value < 0.0f ? 0.0f : value > 1.0f ? 1.0f : value;
        return static_cast<unsigned>(std::lround(static_cast<double>(clamped) * 255.0));
    };

    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x%02x", byte(color.x), byte(color.y), byte(color.z), byte(color.w));
    return buffer;
}

// ----- FontRegistry_t ----------------------------------------------------------------------------------------------------------------------

FontRegistry_t::FontRegistry_t() = default;

FontRegistry_t::~FontRegistry_t() = default;

bool FontRegistry_t::Set(std::string_view name, ImFont *font)
{
    AssertInAnyUiQueue();

    if (!Details::IsValidName(name))
    {
        OVERLAYUI_ERROR("FontRegistry: font not registered: \"%.*s\" is not a valid name", static_cast<int>(name.size()), name.data());
        return false;
    }
    if (font == nullptr)
    {
        OVERLAYUI_ERROR("FontRegistry: font \"%.*s\" not registered: no font", static_cast<int>(name.size()), name.data());
        return false;
    }

    const auto found = _Slots.find(name);
    if (found == _Slots.end())
        _Slots.emplace(std::string(name), std::make_shared<FontSlot_t>()).first->second->Font = font;
    else
        found->second->Font = font;
    return true;
}

bool FontRegistry_t::Remove(std::string_view name)
{
    AssertInAnyUiQueue();

    const auto found = _Slots.find(name);
    if (found == _Slots.end() || found->second->Font == nullptr)
        return false;
    found->second->Font = nullptr;
    return true;
}

ImFont *FontRegistry_t::Find(std::string_view name) const
{
    AssertInAnyUiQueue();

    const auto found = _Slots.find(name);
    return found == _Slots.end() ? nullptr : found->second->Font;
}

std::shared_ptr<FontSlot_t> FontRegistry_t::FindSlot(std::string_view name) const
{
    AssertInAnyUiQueue();

    const auto found = _Slots.find(name);
    if (found == _Slots.end() || found->second->Font == nullptr)
        return nullptr;
    return found->second;
}

std::vector<std::string> FontRegistry_t::Names() const
{
    AssertInAnyUiQueue();

    std::vector<std::string> names;
    for (const auto &entry : _Slots)
    {
        if (entry.second->Font != nullptr)
            names.push_back(entry.first);
    }
    return names;
}

// ----- Style_t ---------------------------------------------------------------------------------------------------------------------------

void Style_t::Merge(const Style_t &over)
{
    for (const StyleColor_t &color : over.Colors)
        SetColor(*this, color.Index, color.Value);
    for (const StyleVar_t &var : over.Vars)
        SetVar(*this, var);
    if (over.Opacity)
        Opacity = over.Opacity;
    if (over.Font != nullptr)
    {
        Font     = over.Font;
        FontName = over.FontName;
    }
    if (over.FontSize)
        FontSize = over.FontSize;
}

const StyleColor_t *Style_t::FindColor(ImGuiCol index) const
{
    for (const StyleColor_t &color : Colors)
    {
        if (color.Index == index)
            return &color;
    }
    return nullptr;
}

const StyleVar_t *Style_t::FindVar(ImGuiStyleVar index) const
{
    for (const StyleVar_t &var : Vars)
    {
        if (var.Index == index)
            return &var;
    }
    return nullptr;
}

std::string Style_t::Describe() const
{
    using Details::Json_t;

    Json_t json = Json_t::object();
    for (const StyleColor_t &color : Colors)
        json[ColorName(color.Index)] = FormatColor(color.Value);
    for (const StyleVar_t &var : Vars)
    {
        const VarInfo_t *info = FindVarInfo(var.Index);
        const char *name      = info != nullptr ? info->Name : "?";
        if (var.IsVec2)
            json[name] = Json_t::array({RoundForJson(var.Value.x), RoundForJson(var.Value.y)});
        else
            json[name] = RoundForJson(var.Value.x);
    }
    if (Opacity)
        json["Opacity"] = RoundForJson(*Opacity);
    if (Font != nullptr)
        json["Font"] = FontName;
    if (FontSize)
        json["FontSize"] = RoundForJson(*FontSize);
    return Details::DumpJson(json);
}

// ----- StyleScope_t ----------------------------------------------------------------------------------------------------------------------

void StyleScope_t::Push(const Style_t &style)
{
    for (const StyleColor_t &color : style.Colors)
    {
        const bool known = std::any_of(_Pushed.begin(), _Pushed.end(), [&](const PushedColor_t &pushed) { return pushed.Index == color.Index; });
        if (!known)
            _Pushed.push_back(PushedColor_t{color.Index, ImGui::GetStyle().Colors[color.Index]});
        ImGui::PushStyleColor(color.Index, color.Value);
        ++_Colors;
    }

    if (style.Opacity)
    {
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * *style.Opacity);
        ++_Vars;
    }

    for (const StyleVar_t &var : style.Vars)
    {
        if (var.IsVec2)
            ImGui::PushStyleVar(var.Index, var.Value);
        else
            ImGui::PushStyleVar(var.Index, var.Value.x);
        ++_Vars;
    }

    ImFont *font     = style.Font != nullptr ? style.Font->Font : nullptr;
    const float size = style.FontSize.value_or(0.0f);
    if (font != nullptr || size > 0.0f)
    {
        ImGui::PushFont(font, size);
        ++_Fonts;
    }
}

void StyleScope_t::Pop()
{
    // Without a context (it was destroyed under the scope) there is nothing left to restore.
    if (ImGui::GetCurrentContext() != nullptr)
    {
        for (; _Fonts > 0; --_Fonts)
            ImGui::PopFont();
        if (_Vars > 0)
            ImGui::PopStyleVar(_Vars);
        if (_Colors > 0)
            ImGui::PopStyleColor(_Colors);
    }
    _Colors = 0;
    _Vars   = 0;
    _Pushed.clear();
    _Fonts = 0;
}

ParentColorsScope_t::ParentColorsScope_t(const StyleScope_t *scope)
{
    if (scope == nullptr || ImGui::GetCurrentContext() == nullptr)
        return;
    for (const StyleScope_t::PushedColor_t &pushed : scope->_Pushed)
    {
        ImGui::PushStyleColor(pushed.Index, pushed.Previous);
        ++_Colors;
    }
}

ParentColorsScope_t::~ParentColorsScope_t()
{
    if (_Colors > 0 && ImGui::GetCurrentContext() != nullptr)
        ImGui::PopStyleColor(_Colors);
}

// ----- Selectors -----------------------------------------------------------------------------------------------------------------------

int StyleSelector_t::Specificity() const
{
    return (Name.empty() ? 0 : 100) + (Class.empty() ? 0 : 10) + (Type.empty() ? 0 : 1);
}

bool StyleSelector_t::Matches(const StyleTarget_t &target) const
{
    if (!Name.empty() && target.Name != Name)
        return false;
    if (!Type.empty() && target.Type != Type)
        return false;
    if (!Class.empty() && !HasClass(target.Class, Class))
        return false;
    return true;
}

std::string StyleSelector_t::ToString() const
{
    if (!Name.empty())
        return "#" + Name;
    if (Type.empty() && Class.empty())
        return "*";
    return Type + (Class.empty() ? std::string() : "." + Class);
}

bool StyleSelector_t::Parse(std::string_view text, StyleSelector_t &selector, std::string &error)
{
    text     = Trim(text);
    selector = StyleSelector_t();

    const auto invalid = [&](const char *reason)
    {
        error = "invalid selector \"" + std::string(text) + "\": " + reason;
        return false;
    };

    if (text.empty())
        return invalid("it is empty");
    if (text == "*")
        return true;

    if (text.find(' ') != std::string_view::npos || text.find('>') != std::string_view::npos || text.find('+') != std::string_view::npos)
        return invalid("descendant and combined selectors are not supported");

    if (text.front() == '#')
    {
        const std::string_view name = text.substr(1);
        if (!Details::IsValidName(name))
            return invalid("a name is letters, digits and '_', not starting with a digit");
        selector.Name = std::string(name);
        return true;
    }

    const size_t dot            = text.find('.');
    const std::string_view type = text.substr(0, dot);
    const std::string_view cls  = dot == std::string_view::npos ? std::string_view() : text.substr(dot + 1);
    if (!type.empty() && !Details::IsValidName(type))
        return invalid("expected Type, .class, Type.class, #name or *");
    if (dot != std::string_view::npos && (cls.empty() || !std::all_of(cls.begin(), cls.end(), IsClassChar)))
        return invalid("a class is letters, digits, '_' and '-', and a selector has only one");

    selector.Type  = std::string(type);
    selector.Class = std::string(cls);
    return true;
}

// ----- Declarations ----------------------------------------------------------------------------------------------------------------------

std::optional<Style_t> ParseStyleBlock(const DocValue_t &block, const FontRegistry_t *fonts, std::string_view pointer, std::vector<LoadError_t> &errors, size_t maxErrors)
{
    const size_t errorsBefore = errors.size();

    const auto fail = [&](LoadErrorKind_e kind, std::string valuePointer, std::string message)
    {
        LoadError_t error;
        error.Kind    = kind;
        error.Pointer = std::move(valuePointer);
        error.Message = std::move(message);
        errors.push_back(std::move(error));
    };

    if (!block.IsObject())
    {
        fail(LoadErrorKind_e::InvalidValue, std::string(pointer), KindMessage("an object of style declarations", block));
        return std::nullopt;
    }

    Style_t style;
    for (const DocMember_t &member : block.Members())
    {
        if (errors.size() >= maxErrors)
            break;

        const std::string memberPointer = AppendPointer(pointer, member.Key);
        const auto found                = Declarations().find(member.Key);
        if (found == Declarations().end())
        {
            fail(LoadErrorKind_e::UnknownProperty, memberPointer, "unknown style property \"" + member.Key + "\"");
            continue;
        }

        const DocValue_t &value = member.Value;
        switch (found->second.Kind)
        {
            case Declaration_e::Color:
            {
                ImVec4 color;
                if (!value.IsString())
                    fail(LoadErrorKind_e::InvalidValue, memberPointer, KindMessage("a color (\"#rrggbb\")", value));
                else if (!TryParseColor(value.GetString(), color))
                    fail(
                        LoadErrorKind_e::InvalidValue,
                        memberPointer,
                        "invalid color \"" + value.GetString() + "\" (expected #rgb, #rgba, #rrggbb, #rrggbbaa, rgb(r, g, b), rgba(r, g, b, a) or transparent)");
                else
                    SetColor(style, kColors[found->second.Index].Index, color);
                break;
            }

            case Declaration_e::Var:
            {
                const VarInfo_t &info = kVars[found->second.Index];
                const auto bad        = [&](const DocValue_t &culprit, std::string culpritPointer)
                {
                    fail(
                        LoadErrorKind_e::InvalidValue,
                        std::move(culpritPointer),
                        KindMessage(info.IsVec2 ? "a number or [x, y]" : "a number", culprit) + " (" + member.Key + ": " + RangeText(info.Range) + ")");
                };

                const auto valid = [&](const DocValue_t &number) { return number.IsNumber() && std::isfinite(number.GetDouble()) && InRange(info.Range, number.GetDouble()); };

                StyleVar_t var;
                var.Index  = info.Index;
                var.IsVec2 = info.IsVec2;
                if (info.IsVec2 && value.IsArray())
                {
                    if (value.Items().size() != 2)
                    {
                        fail(LoadErrorKind_e::InvalidValue, memberPointer, "expected [x, y], got an Array of " + std::to_string(value.Items().size()) + " items");
                    }
                    else if (!valid(value.Items()[0]))
                    {
                        bad(value.Items()[0], AppendPointer(memberPointer, size_t(0)));
                    }
                    else if (!valid(value.Items()[1]))
                    {
                        bad(value.Items()[1], AppendPointer(memberPointer, size_t(1)));
                    }
                    else
                    {
                        var.Value = ImVec2(static_cast<float>(value.Items()[0].GetDouble()), static_cast<float>(value.Items()[1].GetDouble()));
                        SetVar(style, var);
                    }
                }
                else if (!valid(value))
                {
                    bad(value, memberPointer);
                }
                else
                {
                    const float number = static_cast<float>(value.GetDouble());
                    var.Value          = ImVec2(number, info.IsVec2 ? number : 0.0f);
                    SetVar(style, var);
                }
                break;
            }

            case Declaration_e::Opacity:
            {
                if (!value.IsNumber() || !std::isfinite(value.GetDouble()) || value.GetDouble() < 0.0 || value.GetDouble() > 1.0)
                    fail(LoadErrorKind_e::InvalidValue, memberPointer, KindMessage("a number between 0 and 1", value));
                else
                    style.Opacity = static_cast<float>(value.GetDouble());
                break;
            }

            case Declaration_e::Font:
            {
                if (!value.IsString())
                {
                    fail(LoadErrorKind_e::InvalidValue, memberPointer, KindMessage("the name of a font", value));
                    break;
                }
                if (fonts == nullptr)
                {
                    fail(LoadErrorKind_e::InvalidValue, memberPointer, "unknown font \"" + value.GetString() + "\" (the host registered no fonts)");
                    break;
                }
                std::shared_ptr<FontSlot_t> slot = fonts->FindSlot(value.GetString());
                if (slot == nullptr)
                {
                    fail(LoadErrorKind_e::InvalidValue, memberPointer, "unknown font \"" + value.GetString() + "\" (the host did not register it)");
                    break;
                }
                style.Font     = std::move(slot);
                style.FontName = value.GetString();
                break;
            }

            case Declaration_e::FontSize:
            {
                if (!value.IsNumber() || !std::isfinite(value.GetDouble()) || value.GetDouble() <= 0.0)
                    fail(LoadErrorKind_e::InvalidValue, memberPointer, KindMessage("a number greater than 0 (pixels)", value));
                else
                    style.FontSize = static_cast<float>(value.GetDouble());
                break;
            }
        }
    }

    if (errors.size() != errorsBefore)
        return std::nullopt;
    return style;
}

std::string DescribeStyleProperties()
{
    using Details::Json_t;

    Json_t properties = Json_t::array();
    const auto add    = [&properties](const char *name, const char *type, std::optional<double> minimum, std::optional<double> maximum, const char *description)
    {
        Json_t item;
        item["Name"] = name;
        item["Type"] = type;
        if (minimum)
            item["Min"] = *minimum;
        if (maximum)
            item["Max"] = *maximum;
        if (description != nullptr)
            item["Description"] = description;
        properties.push_back(std::move(item));
    };

    for (const ColorInfo_t &info : kColors)
        add(info.Name, "Color", std::nullopt, std::nullopt, nullptr);
    for (const VarInfo_t &info : kVars)
    {
        const std::optional<double> minimum = info.Range == Range_e::Any ? std::nullopt : std::optional<double>(info.Range == Range_e::AtLeast1 ? 1.0 : 0.0);
        const std::optional<double> maximum = info.Range == Range_e::Unit ? std::optional<double>(1.0) : std::nullopt;
        add(info.Name, info.IsVec2 ? "Vec2" : "Number", minimum, maximum, nullptr);
    }
    add("Opacity", "Number", 0.0, 1.0, "Multiplied with the opacity of the enclosing styles");
    add("Font", "String", std::nullopt, std::nullopt, "The name of a font registered by the host");
    add("FontSize", "Number", std::nullopt, std::nullopt, "Pixels, greater than 0");

    Json_t root;
    root["Properties"] = std::move(properties);
    return Details::DumpJson(root);
}

// ----- StyleSheet_t ----------------------------------------------------------------------------------------------------------------------

std::string StyleSheetResult_t::ErrorText() const
{
    std::string text;
    for (const LoadError_t &error : Errors)
    {
        if (!text.empty())
            text.push_back('\n');
        text += error.ToString();
    }
    return text;
}

StyleSheet_t::StyleSheet_t()
    : _Id(g_NextSheetId.fetch_add(1, std::memory_order_relaxed))
{
}

StyleSheetResult_t StyleSheet_t::Parse(std::string_view json, const FontRegistry_t *fonts, const LoadLimits_t &limits)
{
    DocumentResult_t parsed = ParseJsonDocument(json, limits);
    if (!parsed.Ok)
    {
        StyleSheetResult_t result;
        result.Errors.push_back(std::move(parsed.Error));
        return result;
    }
    return FromDocument(parsed.Document, fonts);
}

StyleSheetResult_t StyleSheet_t::FromDocument(const DocValue_t &document, const FontRegistry_t *fonts, std::string_view pointer, size_t maxErrors)
{
    StyleSheetResult_t result;

    if (!document.IsObject())
    {
        LoadError_t error;
        error.Kind    = LoadErrorKind_e::InvalidValue;
        error.Pointer = std::string(pointer);
        error.Message = KindMessage("an object of rules (\"selector\": {declarations})", document);
        result.Errors.push_back(std::move(error));
        return result;
    }

    std::shared_ptr<StyleSheet_t> sheet(new StyleSheet_t());
    std::vector<LoadError_t> &errors = result.Errors;

    try
    {
        for (const DocMember_t &member : document.Members())
        {
            if (errors.size() >= maxErrors)
                break;

            const std::string rulePointer = AppendPointer(pointer, member.Key);
            const size_t errorsBefore     = errors.size();

            StyleRule_t rule;
            rule.Pointer = rulePointer;

            // "Button, .muted": several selectors, one block.
            size_t start = 0;
            while (true)
            {
                const size_t comma = member.Key.find(',', start);
                StyleSelector_t selector;
                std::string message;
                const std::string_view text = std::string_view(member.Key).substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                if (StyleSelector_t::Parse(text, selector, message))
                {
                    rule.Selectors.push_back(std::move(selector));
                }
                else
                {
                    LoadError_t error;
                    error.Kind    = LoadErrorKind_e::InvalidValue;
                    error.Pointer = rulePointer;
                    error.Message = std::move(message);
                    errors.push_back(std::move(error));
                }
                if (comma == std::string::npos)
                    break;
                start = comma + 1;
            }

            std::optional<Style_t> style = ParseStyleBlock(member.Value, fonts, rulePointer, errors, maxErrors);
            if (style && errors.size() == errorsBefore)
            {
                rule.Style = std::move(*style);
                sheet->_Rules.push_back(std::move(rule));
            }
        }
    }
    catch (const std::exception &e)
    {
        // Out of memory: refused, not thrown to the host.
        LoadError_t error;
        error.Kind    = LoadErrorKind_e::Failed;
        error.Message = e.what();
        errors.push_back(std::move(error));
    }
    catch (...)
    {
        LoadError_t error;
        error.Kind    = LoadErrorKind_e::Failed;
        error.Message = "unknown exception";
        errors.push_back(std::move(error));
    }

    if (errors.empty())
        result.Sheet = std::move(sheet);
    return result;
}

Style_t StyleSheet_t::Resolve(const StyleTarget_t &target) const
{
    _ResolveCount.fetch_add(1, std::memory_order_relaxed);

    // The matching rules with the specificity of the most specific selector that matched; the later rule wins a tie (stable order).
    struct Match_t
    {
        int Specificity;
        const StyleRule_t *Rule;
    };
    std::vector<Match_t> matches;

    for (const StyleRule_t &rule : _Rules)
    {
        int best = -1;
        for (const StyleSelector_t &selector : rule.Selectors)
        {
            if (selector.Matches(target))
                best = std::max(best, selector.Specificity());
        }
        if (best >= 0)
            matches.push_back(Match_t{best, &rule});
    }

    std::stable_sort(matches.begin(), matches.end(), [](const Match_t &left, const Match_t &right) { return left.Specificity < right.Specificity; });

    Style_t resolved;
    for (const Match_t &match : matches)
        resolved.Merge(match.Rule->Style);
    return resolved;
}

std::string StyleSheet_t::Describe() const
{
    using Details::Json_t;

    Json_t rules = Json_t::array();
    for (const StyleRule_t &rule : _Rules)
    {
        std::string selector;
        int specificity = 0;
        for (const StyleSelector_t &item : rule.Selectors)
        {
            if (!selector.empty())
                selector += ", ";
            selector += item.ToString();
            specificity = std::max(specificity, item.Specificity());
        }

        Json_t entry;
        entry["Selector"]    = selector;
        entry["Specificity"] = specificity;
        entry["Style"]       = Json_t::parse(rule.Style.Describe());
        rules.push_back(std::move(entry));
    }

    Json_t root;
    root["Rules"] = std::move(rules);
    return Details::DumpJson(root);
}

} // namespace OverlayUi
