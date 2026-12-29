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

#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include <OverlayUi/Style.h>
#include <OverlayUi/UiHost.h>

#include OVERLAYUI_IMGUI_INTERNAL_HEADER

#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

// ----- The application side -----------------------------------------------------------------------------------------------------------

bool Near(float a, float b)
{
    return std::fabs(a - b) < 0.002f;
}

bool Near(const ImVec4 &a, const ImVec4 &b)
{
    return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z) && Near(a.w, b.w);
}

bool Near(const ImVec2 &a, const ImVec2 &b)
{
    return Near(a.x, b.x) && Near(a.y, b.y);
}

constexpr ImVec4 kRed   = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);
constexpr ImVec4 kGreen = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
constexpr ImVec4 kBlue  = ImVec4(0.0f, 0.0f, 1.0f, 1.0f);
constexpr ImVec4 kCyan  = ImVec4(0.0f, 1.0f, 1.0f, 1.0f);
constexpr ImVec4 kWhite = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);

// The depth of the ImGui stacks that a style uses.
struct Depth_t
{
    int Colors = 0;
    int Vars   = 0;
    int Fonts  = 0;

    bool operator==(const Depth_t &other) const { return Colors == other.Colors && Vars == other.Vars && Fonts == other.Fonts; }
};

Depth_t CurrentDepth()
{
    const ImGuiContext &g = *ImGui::GetCurrentContext();
    return Depth_t{g.ColorStack.Size, g.StyleVarStack.Size, g.FontStack.Size};
}

// What a Probe saw of the ImGui style while it was drawn.
struct Seen_t
{
    ImVec4 Text          = ImVec4(0, 0, 0, 0);
    ImVec2 FramePadding  = ImVec2(0, 0);
    ImVec2 ItemSpacing   = ImVec2(0, 0);
    float WindowRounding = 0.0f;
    float Alpha          = 0.0f;
    ImFont *Font         = nullptr;
    float FontSize       = 0.0f;
    Depth_t Depth;
    int Draws = 0;
};

std::map<std::string, Seen_t> g_Seen;

Seen_t &SeenOf(const std::string &tag)
{
    return g_Seen[tag];
}

// Draws one line and records the style in effect.
class Probe_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Probe_t> &type) { type.Property("Tag", &Probe_t::_Tag); }

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        ImGui::TextUnformatted("probe");

        const ImGuiStyle &style = ImGui::GetStyle();
        Seen_t &seen            = g_Seen[_Tag];
        seen.Text               = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        seen.FramePadding       = style.FramePadding;
        seen.ItemSpacing        = style.ItemSpacing;
        seen.WindowRounding     = style.WindowRounding;
        seen.Alpha              = style.Alpha;
        seen.Font               = ImGui::GetFont();
        seen.FontSize           = ImGui::GetFontSize();
        seen.Depth              = CurrentDepth();
        ++seen.Draws;
    }

  private:
    std::string _Tag;
};

// Pushes things it never pops, and throws: the library restores the stacks.
class Thrower_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Thrower_t> &) {}

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        ImGui::BeginGroup();
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(255, 0, 0, 255));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(1.0f, 1.0f));
        ImGui::PushID("unbalanced");
        ImGui::TextUnformatted("before the exception");
        throw std::runtime_error("the host's drawing failed");
    }
};

// Draws nothing and returns at once (a control that leaves early).
class Silent_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Silent_t> &) {}

  protected:
    void OnDraw(const DrawContext_t &) override {}
};

struct Model_t : ViewModel_t
{
    Model_t() { List("Names", &Names); }

    std::vector<std::string> Names;
};

// A queue, an ImGui context with three fonts, and a host with the test controls. Holds a frame of the queue like the other fixtures.
struct StyleFixture_t : QueueFixture_t
{
    StyleFixture_t()
    {
        g_Seen.clear();

        ImFontAtlas *atlas = ImGui::GetIO().Fonts;
        FontA              = atlas->AddFontDefault();
        FontB              = atlas->AddFontDefault();
        FontC              = atlas->AddFontDefault();
        FontD              = atlas->AddFontDefault();

        Host = std::make_unique<UiHost_t>(Queue);
        CHECK(Host->Controls().Register<Probe_t>("Probe"));
        CHECK(Host->Controls().Register<Thrower_t>("Thrower"));
        CHECK(Host->Controls().Register<Silent_t>("Silent"));
        CHECK(Host->ViewModels().Register("Main", Model));
    }

    // The depth of the stacks before and after the frame of the host (inside the ImGui frame): they must be equal.
    FrameStats_t Run()
    {
        FrameStats_t stats;
        Context.RunFrame(
            [&]()
            {
                const Depth_t before = CurrentDepth();
                stats                = Host->Frame();
                const Depth_t after  = CurrentDepth();
                CHECK(before == after);
            });
        return stats;
    }

    View_t *Add(std::string_view id, const std::string &json)
    {
        AddViewResult_t result = Host->AddView(id, json);
        if (!result.Ok())
            std::fprintf(stderr, "    AddView(%.*s): %s\n", static_cast<int>(id.size()), id.data(), result.ErrorText().c_str());
        CHECK(result.Ok());
        return result.View;
    }

    std::shared_ptr<const StyleSheet_t> SetGlobal(const char *json)
    {
        StyleSheetResult_t result = Host->SetGlobalStyles(json);
        if (!result.Ok())
            std::fprintf(stderr, "    SetGlobalStyles: %s\n", result.ErrorText().c_str());
        CHECK(result.Ok());
        return result.Sheet;
    }

    std::shared_ptr<Model_t> Model = std::make_shared<Model_t>();
    ImGuiTestContext_t Context;
    ImFont *FontA = nullptr; // The first font of the atlas: the default one.
    ImFont *FontB = nullptr;
    ImFont *FontC = nullptr;
    ImFont *FontD = nullptr;
    std::unique_ptr<UiHost_t> Host; // Last: destroyed first, in the queue.
};

// A Window around some controls (its children are Probes and friends). `extra` is added to the root object: "Styles", "Style"...
std::string WindowWith(std::string_view children, std::string_view extra = {})
{
    std::string json = R"J({"Type": "Window", "Name": "W", "Title": "T", "ShowWhen": "Always", "Content": {"Type": "StackPanel", "Children": [)J";
    json += children;
    json += "]}";
    if (!extra.empty())
    {
        json += ", ";
        json += extra;
    }
    json += "}";
    return json;
}

// ----- Colors, selectors, sheets (no frame) -----------------------------------------------------------------------------------------

void ColorsAreParsed()
{
    ImVec4 color;
    CHECK(TryParseColor("#f00", color) && Near(color, kRed));
    CHECK(TryParseColor("#0f08", color) && Near(color, ImVec4(0.0f, 1.0f, 0.0f, 0x88 / 255.0f)));
    CHECK(TryParseColor("#0000ff", color) && Near(color, kBlue));
    CHECK(TryParseColor("#FFFFFF80", color) && Near(color, ImVec4(1.0f, 1.0f, 1.0f, 0x80 / 255.0f)));
    CHECK(TryParseColor("  #00ffff  ", color) && Near(color, kCyan));
    CHECK(TryParseColor("rgb(255, 0, 0)", color) && Near(color, kRed));
    CHECK(TryParseColor("RGBA(0,255,0,0.5)", color) && Near(color, ImVec4(0.0f, 1.0f, 0.0f, 0.5f)));
    CHECK(TryParseColor("rgb(127.5, 0, 0)", color) && Near(color.x, 0.5f));
    CHECK(TryParseColor("transparent", color) && Near(color, ImVec4(0, 0, 0, 0)));

    const ImVec4 before = color;
    for (const char *invalid : {"",           "#",         "#ff",          "#fffff",      "#ggg",         "red",         "ff0000",
                                "#1234567",   "rgb(1,2)",  "rgb(1,2,3,4)", "rgba(1,2,3)", "rgb(256,0,0)", "rgb(-1,0,0)", "rgba(0,0,0,2)",
                                "rgb(a,b,c)", "rgb(1,2,3", "rgb 1,2,3)",   "rgb(1,,3)",   "rgb(nan,0,0)", "rgba(0,0,0,)"})
    {
        CHECK(!TryParseColor(invalid, color));
        if (TryParseColor(invalid, color))
            std::fprintf(stderr, "    accepted: \"%s\"\n", invalid);
    }
    CHECK(Near(color, before)); // Untouched by the refusals.

    CHECK(FormatColor(kRed) == "#ff0000ff");
    CHECK(FormatColor(ImVec4(0.0f, 0.0f, 0.0f, 0.5f)) == "#00000080");
    CHECK(TryParseColor(FormatColor(ImVec4(0.2f, 0.4f, 0.6f, 0.8f)), color) && Near(color, ImVec4(0.2f, 0.4f, 0.6f, 0.8f)));
}

void SelectorsAreParsedAndMatched()
{
    StyleSelector_t selector;
    std::string error;

    CHECK(StyleSelector_t::Parse("*", selector, error) && selector.Specificity() == 0 && selector.ToString() == "*");
    CHECK(StyleSelector_t::Parse("Button", selector, error) && selector.Specificity() == 1 && selector.ToString() == "Button");
    CHECK(StyleSelector_t::Parse(".danger", selector, error) && selector.Specificity() == 10 && selector.ToString() == ".danger");
    CHECK(StyleSelector_t::Parse(" Button.danger ", selector, error) && selector.Specificity() == 11 && selector.ToString() == "Button.danger");
    CHECK(StyleSelector_t::Parse("#Send", selector, error) && selector.Specificity() == 100 && selector.ToString() == "#Send");

    // The Class property is a list: the selector matches one of its classes.
    StyleSelector_t danger;
    CHECK(StyleSelector_t::Parse("Button.danger", danger, error));
    CHECK(danger.Matches({"Button", "danger", ""}));
    CHECK(danger.Matches({"Button", "big  danger\tround", ""}));
    CHECK(!danger.Matches({"Button", "dangerous", ""}));
    CHECK(!danger.Matches({"Button", "", ""}));
    CHECK(!danger.Matches({"Text", "danger", ""}));

    StyleSelector_t send;
    CHECK(StyleSelector_t::Parse("#Send", send, error));
    CHECK(send.Matches({"Button", "", "Send"}) && send.Matches({"Text", "x", "Send"}) && !send.Matches({"Button", "", "Other"}) && !send.Matches({"Button", "", ""}));

    CHECK(StyleSelector_t::Parse("*", selector, error) && selector.Matches({"Anything", "", ""}));

    for (const char *invalid : {"", "  ", "Window Button", "Window > Button", "Button:hover", "Button#Send", "Button.", ".a.b", "#", "#1a", "1Button", "Button+Text", ".bad!"})
    {
        const bool accepted = StyleSelector_t::Parse(invalid, selector, error);
        CHECK(!accepted && !error.empty());
        if (accepted)
            std::fprintf(stderr, "    accepted: \"%s\"\n", invalid);
    }
    CHECK(StyleSelector_t::Parse("Window Button", selector, error) || error.find("descendant") != std::string::npos);
}

void ASheetIsReadAndResolvedInCascadeOrder()
{
    StyleSheetResult_t result = StyleSheet_t::Parse(R"J({
        "Button":         {"Text": "#ff0000", "FramePadding": [1, 1]},
        "*":              {"Text": "#00ff00", "FrameRounding": 2, "Opacity": 0.5},
        ".danger":        {"FramePadding": 5},
        "Button.danger":  {"FrameRounding": 7},
        "#Send":          {"Text": "#0000ff"},
        "Text, .muted":   {"ItemSpacing": [3, 4], "Opacity": 0.25},
        "Button":         {}
    })J");
    // A key twice in an object is a syntax error of the document.
    CHECK(!result.Ok() && result.Errors.size() == 1 && result.Errors[0].Kind == LoadErrorKind_e::Syntax);

    result = StyleSheet_t::Parse(R"J({
        "Button":         {"Text": "#ff0000", "FramePadding": [1, 1]},
        "*":              {"Text": "#00ff00", "FrameRounding": 2, "Opacity": 0.5},
        ".danger":        {"FramePadding": 5},
        "Button.danger":  {"FrameRounding": 7},
        "#Send":          {"Text": "#0000ff"},
        "Text, .muted":   {"ItemSpacing": [3, 4], "Opacity": 0.25}
    })J");
    CHECK(result.Ok());
    if (!result.Ok())
    {
        std::fprintf(stderr, "    %s\n", result.ErrorText().c_str());
        return;
    }
    const StyleSheet_t &sheet = *result.Sheet;
    CHECK(sheet.Rules().size() == 6 && sheet.Rules()[4].Selectors.size() == 1 && sheet.Rules()[5].Selectors.size() == 2);
    CHECK(sheet.Rules()[5].Pointer == "/Text, .muted");
    CHECK(sheet.Id() != 0 && StyleSheet_t::Parse("{}").Sheet->Id() != sheet.Id());

    // A plain Button: the type beats `*` (declared before it in the document, but less specific).
    Style_t style = sheet.Resolve({"Button", "", ""});
    CHECK(Near(style.FindColor(ImGuiCol_Text)->Value, kRed) && Near(style.FindVar(ImGuiStyleVar_FramePadding)->Value, ImVec2(1, 1)));
    CHECK(style.FindVar(ImGuiStyleVar_FrameRounding)->Value.x == 2.0f && style.Opacity && Near(*style.Opacity, 0.5f));
    CHECK(style.FindVar(ImGuiStyleVar_ItemSpacing) == nullptr);

    // The class beats the type; type + class beats the class alone.
    style = sheet.Resolve({"Button", "danger", ""});
    CHECK(Near(style.FindVar(ImGuiStyleVar_FramePadding)->Value, ImVec2(5, 5))); // `.danger` (10) over `Button` (1): a single number gives both axes.
    CHECK(style.FindVar(ImGuiStyleVar_FrameRounding)->Value.x == 7.0f);          // `Button.danger` (11) over `*` (0).
    CHECK(Near(style.FindColor(ImGuiCol_Text)->Value, kRed));

    // The name beats everything.
    style = sheet.Resolve({"Button", "danger", "Send"});
    CHECK(Near(style.FindColor(ImGuiCol_Text)->Value, kBlue) && style.FindVar(ImGuiStyleVar_FrameRounding)->Value.x == 7.0f);

    // A list of selectors: either matches; at the same specificity the later rule wins (`Text, .muted` over `*`).
    style = sheet.Resolve({"Text", "", ""});
    CHECK(Near(style.FindVar(ImGuiStyleVar_ItemSpacing)->Value, ImVec2(3, 4)) && Near(*style.Opacity, 0.25f) && Near(style.FindColor(ImGuiCol_Text)->Value, kGreen));
    style = sheet.Resolve({"Button", "muted", ""});
    CHECK(Near(*style.Opacity, 0.25f) && Near(style.FindColor(ImGuiCol_Text)->Value, kRed)); // `.muted` (10) over `*`; the color comes from `Button` (1) over `*` (0).

    CHECK(sheet.Resolve({"Slider", "", ""}).Describe() == R"J({"Text":"#00ff00ff","FrameRounding":2.0,"Opacity":0.5})J");
    CHECK(sheet.ResolveCount() == 6);

    // Same specificity, document order.
    result = StyleSheet_t::Parse(R"J({".a": {"Text": "#ff0000"}, ".b": {"Text": "#00ff00"}})J");
    CHECK(result.Ok());
    CHECK(Near(result.Sheet->Resolve({"X", "a b", ""}).FindColor(ImGuiCol_Text)->Value, kGreen));
    CHECK(Near(result.Sheet->Resolve({"X", "b a", ""}).FindColor(ImGuiCol_Text)->Value, kGreen)); // The order of the classes of the control does not matter.

    // Merge: the declarations of the upper layer replace those of the same name.
    Style_t lower = StyleSheet_t::Parse(R"J({"*": {"Text": "#ff0000", "FramePadding": [1, 2], "Opacity": 0.5}})J").Sheet->Resolve({"X", "", ""});
    Style_t upper = StyleSheet_t::Parse(R"J({"*": {"Text": "#0000ff", "ItemSpacing": 4}})J").Sheet->Resolve({"X", "", ""});
    lower.Merge(upper);
    CHECK(lower.Describe() == R"J({"Text":"#0000ffff","FramePadding":[1.0,2.0],"ItemSpacing":[4.0,4.0],"Opacity":0.5})J");

    // An empty sheet is valid and resolves nothing.
    CHECK(StyleSheet_t::Parse("{}").Ok() && StyleSheet_t::Parse("{}").Sheet->Resolve({"Button", "", ""}).IsEmpty());
}

void ASheetInErrorIsRefusedWithPointers()
{
    const auto check = [](const char *json, LoadErrorKind_e kind, const char *pointer)
    {
        const StyleSheetResult_t result = StyleSheet_t::Parse(json);
        CHECK(!result.Ok() && result.Sheet == nullptr);
        CHECK_SINGLE_ERROR(result.Errors, kind, pointer);
    };

    check(R"J({"Button": {"Text": "red"}})J", LoadErrorKind_e::InvalidValue, "/Button/Text");
    check(R"J({"Button": {"Text": 12}})J", LoadErrorKind_e::InvalidValue, "/Button/Text");
    check(R"J({"Button": {"Text": "#12345"}})J", LoadErrorKind_e::InvalidValue, "/Button/Text");
    check(R"J({"Button": {"Colour": "#fff"}})J", LoadErrorKind_e::UnknownProperty, "/Button/Colour");
    check(R"J({"Button": {"Alpha": 0.5}})J", LoadErrorKind_e::UnknownProperty, "/Button/Alpha");
    check(R"J({"Button": {"FramePadding": -1}})J", LoadErrorKind_e::InvalidValue, "/Button/FramePadding");
    check(R"J({"Button": {"FramePadding": [4, -1]}})J", LoadErrorKind_e::InvalidValue, "/Button/FramePadding/1");
    check(R"J({"Button": {"FramePadding": [4]}})J", LoadErrorKind_e::InvalidValue, "/Button/FramePadding");
    check(R"J({"Button": {"FramePadding": "4"}})J", LoadErrorKind_e::InvalidValue, "/Button/FramePadding");
    check(R"J({"Button": {"FrameRounding": [1, 2]}})J", LoadErrorKind_e::InvalidValue, "/Button/FrameRounding");
    check(R"J({"Button": {"ButtonTextAlign": [0.5, 1.5]}})J", LoadErrorKind_e::InvalidValue, "/Button/ButtonTextAlign/1");
    check(R"J({"Button": {"WindowMinSize": 0}})J", LoadErrorKind_e::InvalidValue, "/Button/WindowMinSize");
    check(R"J({"Button": {"Opacity": 1.5}})J", LoadErrorKind_e::InvalidValue, "/Button/Opacity");
    check(R"J({"Button": {"Opacity": "half"}})J", LoadErrorKind_e::InvalidValue, "/Button/Opacity");
    check(R"J({"Button": {"FontSize": 0}})J", LoadErrorKind_e::InvalidValue, "/Button/FontSize");
    check(R"J({"Button": {"Font": "Small"}})J", LoadErrorKind_e::InvalidValue, "/Button/Font"); // No font registry.
    check(R"J({"Button": {"Text": "{Binding Color}"}})J", LoadErrorKind_e::InvalidValue, "/Button/Text");
    check(R"J({"Button": 12})J", LoadErrorKind_e::InvalidValue, "/Button");
    check(R"J({"Button": []})J", LoadErrorKind_e::InvalidValue, "/Button");
    check(R"J({"Button Text": {}})J", LoadErrorKind_e::InvalidValue, "/Button Text");
    check(R"J({"Button:hover": {}})J", LoadErrorKind_e::InvalidValue, "/Button:hover");
    check(R"J({"Button, ": {}})J", LoadErrorKind_e::InvalidValue, "/Button, ");
    check(R"J([])J", LoadErrorKind_e::InvalidValue, "");
    check(R"J("Button")J", LoadErrorKind_e::InvalidValue, "");
    const StyleSheetResult_t syntax = StyleSheet_t::Parse(R"J({"Button": {"Text": "#fff",}})J");
    CHECK(!syntax.Ok() && syntax.Errors.size() == 1 && syntax.Errors[0].Kind == LoadErrorKind_e::Syntax);

    // A slash and a tilde are escaped in the pointer.
    const StyleSheetResult_t escaped = StyleSheet_t::Parse(R"J({"A~B": {"Text": 1}})J");
    CHECK(!escaped.Ok() && escaped.Errors.size() == 2); // The selector is not valid, and neither is the value.

    // Every error is collected, in document order.
    const StyleSheetResult_t many = StyleSheet_t::Parse(R"J({"Button": {"Text": "x", "Nope": 1}, "Text": {"FramePadding": -2}})J");
    CHECK(!many.Ok() && many.Errors.size() == 3);
    CHECK(many.Errors.size() == 3 && many.Errors[0].Pointer == "/Button/Text" && many.Errors[1].Pointer == "/Button/Nope" && many.Errors[2].Pointer == "/Text/FramePadding");
    CHECK(many.ErrorText().find("/Button/Text: invalid color \"x\"") == 0);

    // The pointer of a sheet that is part of a document carries its prefix; the errors stop at the cap.
    DocumentResult_t document       = ParseJsonDocument(R"J({"a": {"Text": "x"}, "b": {"Text": "y"}, "c": {"Text": "z"}})J");
    const StyleSheetResult_t capped = StyleSheet_t::FromDocument(document.Document, nullptr, "/Styles", 2);
    CHECK(!capped.Ok() && capped.Errors.size() == 2 && capped.Errors[0].Pointer == "/Styles/a/Text" && capped.Errors[1].Pointer == "/Styles/b/Text");
}

void StylePropertiesAreDescribed()
{
    const std::string properties = DescribeStyleProperties();
    CHECK(properties.find(R"J({"Name":"Text","Type":"Color"})J") != std::string::npos);
    CHECK(properties.find(R"J({"Name":"ButtonHovered","Type":"Color"})J") != std::string::npos);
    CHECK(properties.find(R"J({"Name":"FramePadding","Type":"Vec2","Min":0.0})J") != std::string::npos);
    CHECK(properties.find(R"J({"Name":"FrameRounding","Type":"Number","Min":0.0})J") != std::string::npos);
    CHECK(properties.find(R"J({"Name":"ButtonTextAlign","Type":"Vec2","Min":0.0,"Max":1.0})J") != std::string::npos);
    CHECK(properties.find(R"J({"Name":"Opacity","Type":"Number","Min":0.0,"Max":1.0)J") != std::string::npos);
    CHECK(properties.find(R"J({"Name":"Font","Type":"String")J") != std::string::npos);
    CHECK(properties.find("\"Alpha\"") == std::string::npos);

    // The controls say that they have a `Style`.
    QueueFixture_t queue;
    ControlRegistry_t controls;
    CHECK(controls.Describe().find(R"J({"Name":"Style","Type":"Any","Bindable":false,"Required":false,"Default":{},"Description":"Inline style)J") != std::string::npos);
}

// ----- Fonts ---------------------------------------------------------------------------------------------------------------------------

void TheFontRegistryFollowsTheHost()
{
    StyleFixture_t f;
    FontRegistry_t fonts;

    CHECK(fonts.Set("Small", f.FontA) && fonts.Find("Small") == f.FontA);
    CHECK(!fonts.Set("not valid", f.FontA) && !fonts.Set("", f.FontA) && !fonts.Set("Null", nullptr));
    CHECK(fonts.Find("Nope") == nullptr && fonts.FindSlot("Nope") == nullptr);

    std::shared_ptr<FontSlot_t> slot = fonts.FindSlot("Small");
    CHECK(slot != nullptr && slot->Font == f.FontA);

    // Replaced: whoever holds the slot sees the new font.
    CHECK(fonts.Set("Small", f.FontB) && slot->Font == f.FontB && fonts.FindSlot("Small") == slot);
    CHECK(fonts.Set("Big", f.FontC));
    CHECK((fonts.Names() == std::vector<std::string>{"Big", "Small"}));

    // Removed: the slot stays with no font; set again, it is the same slot.
    CHECK(fonts.Remove("Small") && !fonts.Remove("Small") && !fonts.Remove("Nope"));
    CHECK(slot->Font == nullptr && fonts.Find("Small") == nullptr && fonts.FindSlot("Small") == nullptr);
    CHECK((fonts.Names() == std::vector<std::string>{"Big"}));
    CHECK(fonts.Set("Small", f.FontA) && fonts.FindSlot("Small") == slot && slot->Font == f.FontA);

    // A style names a registered font only.
    std::vector<LoadError_t> errors;
    const DocumentResult_t good  = ParseJsonDocument(R"J({"Font": "Small", "FontSize": 20})J");
    std::optional<Style_t> style = ParseStyleBlock(good.Document, &fonts, "/x", errors);
    CHECK(style && errors.empty() && style->Font == slot && style->FontName == "Small" && style->FontSize && *style->FontSize == 20.0f);
    CHECK(style && style->Describe() == R"J({"Font":"Small","FontSize":20.0})J");

    const DocumentResult_t unknown = ParseJsonDocument(R"J({"Font": "Missing"})J");
    CHECK(!ParseStyleBlock(unknown.Document, &fonts, "/x", errors) && errors.size() == 1 && errors[0].Pointer == "/x/Font");
    CHECK(errors.size() == 1 && errors[0].Message.find("unknown font \"Missing\"") == 0);

    // The registry is checked at load time: removed, the name is unknown to a new sheet.
    fonts.Remove("Small");
    errors.clear();
    CHECK(!ParseStyleBlock(good.Document, &fonts, "/x", errors) && errors.size() == 1);
}

// ----- Drawing --------------------------------------------------------------------------------------------------------------------------

void ViewAndInlineStylesApplyInCascadeOrder()
{
    StyleFixture_t f;
    f.Add(
        "V",
        WindowWith(
            R"J({"Type": "Probe", "Tag": "plain"},
                {"Type": "Probe", "Tag": "big", "Class": "big"},
                {"Type": "Probe", "Tag": "named", "Name": "Named", "Class": "big"},
                {"Type": "Probe", "Tag": "inline", "Class": "big", "Style": {"FramePadding": [1, 2], "Opacity": 0.5}},
                {"Type": "Probe", "Tag": "inlineEarly", "Style": {"Text": "#ffffff"}, "Name": "Named2"},
                {"Type": "Probe", "Tag": "after"})J",
            R"J("Styles": {"Probe": {"Text": "#ff0000", "FramePadding": [3, 4]}, ".big": {"FramePadding": [9, 9]}, "#Named": {"Text": "#00ff00"}, "Probe.big": {"WindowRounding": 7}})J"));

    CHECK(f.Run().Drawn);
    CHECK(f.Errors.empty());

    const ImGuiStyle &defaults = ImGui::GetStyle();

    const Seen_t &plain = SeenOf("plain");
    CHECK(plain.Draws == 1 && Near(plain.Text, kRed) && Near(plain.FramePadding, ImVec2(3, 4)) && Near(plain.WindowRounding, defaults.WindowRounding));

    // `.big` beats `Probe`; `Probe.big` beats `.big` for what only it says.
    const Seen_t &big = SeenOf("big");
    CHECK(Near(big.Text, kRed) && Near(big.FramePadding, ImVec2(9, 9)) && Near(big.WindowRounding, 7.0f));

    // `#Named` beats both.
    const Seen_t &named = SeenOf("named");
    CHECK(Near(named.Text, kGreen) && Near(named.FramePadding, ImVec2(9, 9)) && Near(named.WindowRounding, 7.0f));

    // The inline style is the highest layer: it beats the rules of the view whatever their specificity, declaration by declaration.
    const Seen_t &inlined = SeenOf("inline");
    CHECK(Near(inlined.FramePadding, ImVec2(1, 2)) && Near(inlined.Alpha, 0.5f) && Near(inlined.Text, kRed) && Near(inlined.WindowRounding, 7.0f));
    CHECK(Near(SeenOf("inlineEarly").Text, kWhite) && Near(SeenOf("inlineEarly").FramePadding, ImVec2(3, 4)));

    // Nothing leaked to the next sibling, and the stacks are back.
    const Seen_t &after = SeenOf("after");
    CHECK(Near(after.Text, kRed) && Near(after.FramePadding, ImVec2(3, 4)) && Near(after.Alpha, 1.0f) && Near(after.WindowRounding, defaults.WindowRounding));
}

void TheGlobalSheetIsTheLowestLayer()
{
    StyleFixture_t f;
    f.SetGlobal(R"J({
        "*":      {"WindowRounding": 1, "ItemSpacing": [10, 11]},
        "Probe":  {"Text": "#0000ff", "FramePadding": [5, 5]},
        "#P":     {"Text": "#00ffff"}
    })J");

    // V1 has rules of its own, V2 does not.
    f.Add(
        "V1",
        WindowWith(
            R"J({"Type": "Probe", "Tag": "v1P", "Name": "P"},
                {"Type": "Probe", "Tag": "v1Q"},
                {"Type": "Probe", "Tag": "v1R", "Name": "R", "Style": {"Text": "#ffffff"}})J",
            R"J("Styles": {"Probe": {"Text": "#ff0000"}})J"));
    f.Add("V2", WindowWith(R"J({"Type": "Probe", "Tag": "v2P", "Name": "P"}, {"Type": "Probe", "Tag": "v2Q"})J"));

    CHECK(f.Run().ViewsDrawn == 2);
    CHECK(f.Errors.empty());

    // Global only: the name beats the type, inside the layer.
    CHECK(Near(SeenOf("v2P").Text, kCyan) && Near(SeenOf("v2Q").Text, kBlue));
    CHECK(Near(SeenOf("v2P").FramePadding, ImVec2(5, 5)) && Near(SeenOf("v2P").ItemSpacing, ImVec2(10, 11)) && Near(SeenOf("v2P").WindowRounding, 1.0f));

    // The `Probe` rule of the view beats the `#P` rule of the global sheet: a layer wins over the specificity of the layer under it.
    CHECK(Near(SeenOf("v1P").Text, kRed) && Near(SeenOf("v1Q").Text, kRed));
    // ...but only for what it says: the rest comes from the global sheet.
    CHECK(Near(SeenOf("v1P").FramePadding, ImVec2(5, 5)) && Near(SeenOf("v1Q").ItemSpacing, ImVec2(10, 11)));
    // The inline style beats both.
    CHECK(Near(SeenOf("v1R").Text, kWhite) && Near(SeenOf("v1R").FramePadding, ImVec2(5, 5)));
}

void ReplacingTheGlobalSheetReachesTheLoadedViews()
{
    StyleFixture_t f;
    const auto sheetA = f.SetGlobal(R"J({"Probe": {"Text": "#ff0000"}})J");
    View_t *view =
        f.Add("V", WindowWith(R"J({"Type": "Probe", "Tag": "a"}, {"Type": "Probe", "Tag": "b", "Name": "B"}, {"Type": "Probe", "Tag": "c", "Style": {"FramePadding": [2, 2]}})J"));

    f.Run();
    CHECK(Near(SeenOf("a").Text, kRed) && Near(SeenOf("b").Text, kRed) && Near(SeenOf("c").Text, kRed));
    CHECK(view->GlobalStyles() == sheetA);

    // Window, StackPanel and three Probes: each description resolved the sheet once, and a frame resolves nothing.
    CHECK(sheetA->ResolveCount() == 5);
    for (int i = 0; i < 30; ++i)
        f.Run();
    CHECK(sheetA->ResolveCount() == 5);

    // A new sheet: the same views, not reloaded (the controls are the same objects), draw with it at the next frame.
    const Control_t *probeB = view->FindByName("B");
    const auto sheetB       = f.SetGlobal(R"J({"Probe": {"Text": "#00ff00"}, "#B": {"Text": "#0000ff"}})J");
    CHECK(sheetB != sheetA && sheetB->Id() != sheetA->Id());
    f.Run();
    CHECK(Near(SeenOf("a").Text, kGreen) && Near(SeenOf("b").Text, kBlue) && Near(SeenOf("c").Text, kGreen));
    CHECK(Near(SeenOf("c").FramePadding, ImVec2(2, 2))); // Its inline style is still over the new global sheet.
    CHECK(view->FindByName("B") == probeB && view->GlobalStyles() == sheetB);
    CHECK(sheetB->ResolveCount() == 5 && sheetA->ResolveCount() == 5);
    for (int i = 0; i < 10; ++i)
        f.Run();
    CHECK(sheetB->ResolveCount() == 5);

    // A sheet that is refused changes nothing: the errors come back and the previous one stays.
    StyleSheetResult_t refused = f.Host->SetGlobalStyles(R"J({"Probe": {"Text": "#nothex"}})J");
    CHECK(!refused.Ok());
    CHECK_SINGLE_ERROR(refused.Errors, LoadErrorKind_e::InvalidValue, "/Probe/Text");
    refused = f.Host->SetGlobalStyles(R"J({"Probe": )J");
    CHECK(!refused.Ok() && refused.Errors.size() == 1 && refused.Errors[0].Kind == LoadErrorKind_e::Syntax);
    CHECK(f.Host->GlobalStyles() == sheetB);
    f.Run();
    CHECK(Near(SeenOf("a").Text, kGreen));

    // No global sheet: the controls are drawn with the style of ImGui again.
    f.Host->ClearGlobalStyles();
    CHECK(f.Host->GlobalStyles() == nullptr);
    f.Run();
    CHECK(Near(SeenOf("a").Text, ImGui::GetStyle().Colors[ImGuiCol_Text]) && Near(SeenOf("c").FramePadding, ImVec2(2, 2)));
    CHECK(view->GlobalStyles() == nullptr);
    CHECK(f.Errors.empty());
}

void StacksAreBalancedWhateverTheControlDoes()
{
    StyleFixture_t f;
    const auto style = R"J("Style": {"Text": "#ff0000", "Button": "#00ff00", "FramePadding": [2, 2], "ItemSpacing": 3, "Opacity": 0.5})J";

    std::string children = R"J({"Type": "Probe", "Tag": "before"},)J";
    // An invisible control with a style pushes nothing, and neither do its descendants.
    children += std::string(R"J({"Type": "Probe", "Tag": "invisible", "Visible": false,)J") + style + R"J(},)J";
    children += std::string(R"J({"Type": "StackPanel", "Visible": false, )J") + style + R"J(, "Children": [{"Type": "Probe", "Tag": "hiddenChild"}]},)J";
    children += R"J({"Type": "Probe", "Tag": "afterInvisible"},)J";
    // A control that draws nothing and returns at once.
    children += std::string(R"J({"Type": "Silent",)J") + style + R"J(},)J";
    children += R"J({"Type": "Probe", "Tag": "afterSilent"},)J";
    // A control that throws in the middle of its drawing, with its own pushes undone by nobody.
    children += std::string(R"J({"Type": "Thrower",)J") + style + R"J(},)J";
    children += R"J({"Type": "Probe", "Tag": "afterThrower"},)J";
    // A styled control with a styled child: both pop.
    children += std::string(R"J({"Type": "StackPanel",)J") + style +
                R"J(, "Children": [{"Type": "Probe", "Tag": "inner", "Style": {"Text": "#0000ff"}}, {"Type": "Probe", "Tag": "inner2"}]},)J";
    children += R"J({"Type": "Probe", "Tag": "tail"})J";

    f.Add("V", WindowWith(children, style));

    for (int frame = 0; frame < 3; ++frame)
        CHECK(f.Run().Drawn); // Run() checks that the stacks are as deep after the frame as before it.

    const ImVec4 defaultText = ImGui::GetStyle().Colors[ImGuiCol_Text];
    CHECK(SeenOf("invisible").Draws == 0 && SeenOf("hiddenChild").Draws == 0);
    CHECK(SeenOf("before").Draws == 3 && SeenOf("tail").Draws == 3);

    // The window itself has the style (it is inherited): the siblings that follow a styled control see the window's style, nothing more.
    const Depth_t windowDepth = SeenOf("before").Depth;
    CHECK(Near(SeenOf("before").Text, kRed) && Near(SeenOf("before").Alpha, 0.5f) && windowDepth.Colors >= 2);
    for (const char *tag : {"afterInvisible", "afterSilent", "afterThrower", "tail"})
    {
        CHECK(SeenOf(tag).Depth == windowDepth);
        CHECK(Near(SeenOf(tag).Text, kRed) && Near(SeenOf(tag).Alpha, 0.5f) && Near(SeenOf(tag).FramePadding, ImVec2(2, 2)));
        if (!(SeenOf(tag).Depth == windowDepth))
            std::fprintf(
                stderr,
                "    %s: depth %d/%d/%d, expected %d/%d/%d\n",
                tag,
                SeenOf(tag).Depth.Colors,
                SeenOf(tag).Depth.Vars,
                SeenOf(tag).Depth.Fonts,
                windowDepth.Colors,
                windowDepth.Vars,
                windowDepth.Fonts);
    }

    // Opacity multiplies: window 0.5, then the panel 0.5 again for what is inside it.
    CHECK(Near(SeenOf("inner").Alpha, 0.25f) && Near(SeenOf("inner2").Alpha, 0.25f));
    CHECK(Near(SeenOf("inner").Text, kBlue) && Near(SeenOf("inner2").Text, kRed));
    CHECK(SeenOf("inner").Depth.Colors == windowDepth.Colors + 3 && SeenOf("inner2").Depth.Colors == windowDepth.Colors + 2); // The panel's two colors, and the inner one's.
    CHECK(Near(SeenOf("tail").Alpha, 0.5f));                                                                                  // Not 0.25: the panel popped it.
    (void)defaultText;

    // The exception of the host's control is reported once, not at each frame.
    CHECK(f.Count("drawing failed") == 1);
}

void TheStyleOfATemplateIsResolvedOncePerDescription()
{
    StyleFixture_t f;
    for (int i = 0; i < 20; ++i)
        f.Model->Names.push_back("item " + std::to_string(i));

    const auto sheet = f.SetGlobal(R"J({"Probe": {"Text": "#ff0000"}, ".row": {"FramePadding": [6, 6]}})J");
    f.Add(
        "V",
        R"J({"Type": "Window", "Name": "W", "Title": "T", "ShowWhen": "Always", "DataContext": "{Binding ViewModel=Main}",
            "Content": {"Type": "ItemsControl", "Items": "{Binding Names}", "ItemTemplate": {"Type": "Probe", "Tag": "item", "Class": "row"}}})J");

    for (int frame = 0; frame < 5; ++frame)
        f.Run();

    // Twenty instances per frame, one resolution for their description (and one each for the window and the list).
    CHECK(SeenOf("item").Draws == 20 * 5);
    CHECK(Near(SeenOf("item").Text, kRed) && Near(SeenOf("item").FramePadding, ImVec2(6, 6)));
    CHECK(sheet->ResolveCount() == 3);

    f.Model->Names.push_back("one more");
    f.Run();
    CHECK(SeenOf("item").Draws == 20 * 5 + 21 && sheet->ResolveCount() == 3);
    CHECK(f.Errors.empty());
}

void FontsAreNamedAndProvidedByTheHost()
{
    StyleFixture_t f;
    CHECK(f.Host->Fonts().Set("Small", f.FontB));
    CHECK(f.Host->Fonts().Set("Big", f.FontC));

    f.SetGlobal(R"J({"Probe": {"Font": "Small"}, "#Sized": {"FontSize": 30}})J");
    f.Add(
        "V",
        WindowWith(
            R"J({"Type": "Probe", "Tag": "small"},
                {"Type": "Probe", "Tag": "big", "Style": {"Font": "Big"}},
                {"Type": "Probe", "Tag": "sized", "Name": "Sized"},
                {"Type": "Probe", "Tag": "both", "Style": {"Font": "Big", "FontSize": 24}},
                {"Type": "Silent", "Style": {"Font": "Big"}})J",
            R"J("Styles": {"Silent": {"Font": "Small"}})J"));

    f.Run();
    CHECK(SeenOf("small").Font == f.FontB && SeenOf("big").Font == f.FontC);
    CHECK(SeenOf("sized").Font == f.FontB && Near(SeenOf("sized").FontSize, 30.0f)); // The font of the `Probe` rule and the size of the `#Sized` one.
    CHECK(SeenOf("both").Font == f.FontC && Near(SeenOf("both").FontSize, 24.0f));
    CHECK(SeenOf("small").Depth.Fonts == SeenOf("big").Depth.Fonts); // One font entry per control: the stack does not grow with the nesting.

    // The host rebuilt its atlas: it registers the new font under the same name and the loaded views follow, nothing is reloaded.
    CHECK(f.Host->Fonts().Set("Small", f.FontD));
    f.Run();
    CHECK(SeenOf("small").Font == f.FontD && SeenOf("big").Font == f.FontC && SeenOf("sized").Font == f.FontD);

    // The font is removed (before it is destroyed): the controls are drawn with the font around them, the stacks stay balanced.
    ImFont *const defaultFont = f.FontA;
    CHECK(f.Host->Fonts().Remove("Small") && f.Host->Fonts().Remove("Big"));
    f.Run();
    CHECK(SeenOf("small").Font == defaultFont && SeenOf("big").Font == defaultFont);
    CHECK(Near(SeenOf("both").FontSize, 24.0f)); // A size still applies without a font.

    // A new view cannot name it any more, and when the host registers it again the first views use it again.
    AddViewResult_t added = f.Host->AddView("W2", WindowWith(R"J({"Type": "Probe", "Style": {"Font": "Big"}})J"));
    CHECK(!added.Ok());
    CHECK_SINGLE_ERROR(added.Errors, LoadErrorKind_e::InvalidValue, "/Content/Children/0/Style/Font");
    CHECK(f.Host->Fonts().Set("Big", f.FontB));
    f.Run();
    CHECK(SeenOf("big").Font == f.FontB);
    CHECK(f.Host->AddView("W2", WindowWith(R"J({"Type": "Probe", "Style": {"Font": "Big"}})J")).Ok());

    // The sheet of the global layer is checked against the registry too.
    StyleSheetResult_t refused = f.Host->SetGlobalStyles(R"J({"Probe": {"Font": "Huge"}})J");
    CHECK_SINGLE_ERROR(refused.Errors, LoadErrorKind_e::InvalidValue, "/Probe/Font");
    CHECK(f.Errors.empty());
}

void StyleErrorsInAViewHaveTheirPointers()
{
    StyleFixture_t f;

    const auto refused = [&](const std::string &json)
    {
        AddViewResult_t result = f.Host->AddView("Bad", json);
        CHECK(!result.Ok() && result.Status == AddViewStatus_e::Invalid && f.Host->FindView("Bad") == nullptr);
        return result;
    };

    // The `Styles` of the view.
    CHECK_SINGLE_ERROR(refused(R"J({"Type": "Window", "Styles": {"Probe": {"Text": "red"}}})J").Errors, LoadErrorKind_e::InvalidValue, "/Styles/Probe/Text");
    CHECK_SINGLE_ERROR(refused(R"J({"Type": "Window", "Styles": {"Probe": {"Colour": "#fff"}}})J").Errors, LoadErrorKind_e::UnknownProperty, "/Styles/Probe/Colour");
    CHECK_SINGLE_ERROR(refused(R"J({"Type": "Window", "Styles": {"Probe Q": {}}})J").Errors, LoadErrorKind_e::InvalidValue, "/Styles/Probe Q");
    CHECK_SINGLE_ERROR(refused(R"J({"Type": "Window", "Styles": []})J").Errors, LoadErrorKind_e::InvalidValue, "/Styles");
    CHECK_SINGLE_ERROR(refused(R"J({"Type": "Window", "Styles": {"Probe": {"FramePadding": [1, -1]}}})J").Errors, LoadErrorKind_e::InvalidValue, "/Styles/Probe/FramePadding/1");
    CHECK_SINGLE_ERROR(refused(R"J({"Type": "Window", "Styles": {"Probe": {"Font": "Nope"}}})J").Errors, LoadErrorKind_e::InvalidValue, "/Styles/Probe/Font");

    // The inline `Style`.
    CHECK_SINGLE_ERROR(refused(WindowWith(R"J({"Type": "Probe", "Style": {"Text": "#xyz"}})J")).Errors, LoadErrorKind_e::InvalidValue, "/Content/Children/0/Style/Text");
    CHECK_SINGLE_ERROR(refused(WindowWith(R"J({"Type": "Probe", "Style": {"Nope": 1}})J")).Errors, LoadErrorKind_e::UnknownProperty, "/Content/Children/0/Style/Nope");
    CHECK_SINGLE_ERROR(refused(WindowWith(R"J({"Type": "Probe", "Style": "red"})J")).Errors, LoadErrorKind_e::InvalidValue, "/Content/Children/0/Style");
    CHECK_SINGLE_ERROR(refused(WindowWith(R"J({"Type": "Probe", "Style": {"Text": "{Binding Color}"}})J")).Errors, LoadErrorKind_e::InvalidValue, "/Content/Children/0/Style/Text");

    // In a template too.
    CHECK_SINGLE_ERROR(
        refused(R"J({"Type": "Window", "Content": {"Type": "ItemsControl", "Items": "{Binding Names}", "ItemTemplate": {"Type": "Probe", "Style": {"Text": "x"}}}})J").Errors,
        LoadErrorKind_e::InvalidValue,
        "/Content/ItemTemplate/Style/Text");

    // All the errors, the sheet of the view first (it is read before the controls), then the document in order.
    const AddViewResult_t both = refused(R"J({"Type": "Window", "Content": {"Type": "Nope"}, "Styles": {"Probe": {"Text": "x"}}})J");
    CHECK(both.Errors.size() == 2 && both.Errors[0].Pointer == "/Styles/Probe/Text" && both.Errors[1].Pointer == "/Content/Type");

    // A view that fails creates nothing and styles nothing.
    CHECK(f.Host->ViewIds().empty());
    CHECK(f.Run().ViewsDrawn == 0);

    // `Styles` is a view-level property only for a loader that is told so: otherwise it is an unknown property of the root control.
    ControlRegistry_t controls;
    ConverterRegistry_t converters;
    const ViewLoadResult_t plain = ViewLoader_t(controls, &converters).Load("V", R"J({"Type": "Window", "Styles": {}})J");
    CHECK_SINGLE_ERROR(plain.Errors, LoadErrorKind_e::UnknownProperty, "/Styles");

    LoadOptions_t options;
    options.ViewProperties         = {std::string(kViewStylesProperty)};
    const ViewLoadResult_t enabled = ViewLoader_t(controls, &converters, options).Load("V", R"J({"Type": "Window", "Styles": {"Window": {"WindowRounding": 4}}})J");
    CHECK(enabled.Ok());
    CHECK(enabled.Ok() && enabled.View->FindViewProperty("Styles") != nullptr && enabled.View->Root().Description()->LocalStyle() != nullptr);
    CHECK(enabled.Ok() && enabled.View->Root().Description()->LocalStyle()->Describe() == R"J({"WindowRounding":4.0})J");
    CHECK(enabled.Ok() && enabled.View->Root().Description()->IsGiven("Style") == false);
}

void MultipleClassesAndTheStyleOfAWindow()
{
    StyleFixture_t f;
    f.Add(
        "V",
        R"J({"Type": "Window", "Name": "W", "Title": "T", "ShowWhen": "Always", "Class": "panel dark",
            "Styles": {".panel": {"WindowRounding": 9, "Text": "#ff0000"}, ".dark": {"WindowPadding": [2, 3]}, "Window.dark": {"ItemSpacing": 5}},
            "Content": {"Type": "Probe", "Tag": "p"}})J");
    f.Run();

    // The window's style is pushed before its Begin (the window uses WindowPadding and WindowRounding then) and the content inherits all of it.
    CHECK(Near(SeenOf("p").WindowRounding, 9.0f) && Near(SeenOf("p").Text, kRed) && Near(SeenOf("p").ItemSpacing, ImVec2(5, 5)));
    const ImGuiWindow *window = ImGui::FindWindowByName("T###V/W");
    CHECK(window != nullptr);
    if (window != nullptr)
        CHECK(Near(window->WindowRounding, 9.0f) && Near(window->WindowPadding, ImVec2(2, 3)));
}

const TestCase_t g_Tests[] = {
    TEST_CASE(ColorsAreParsed),
    TEST_CASE(SelectorsAreParsedAndMatched),
    TEST_CASE(ASheetIsReadAndResolvedInCascadeOrder),
    TEST_CASE(ASheetInErrorIsRefusedWithPointers),
    TEST_CASE(StylePropertiesAreDescribed),
    TEST_CASE(TheFontRegistryFollowsTheHost),
    TEST_CASE(ViewAndInlineStylesApplyInCascadeOrder),
    TEST_CASE(TheGlobalSheetIsTheLowestLayer),
    TEST_CASE(ReplacingTheGlobalSheetReachesTheLoadedViews),
    TEST_CASE(StacksAreBalancedWhateverTheControlDoes),
    TEST_CASE(TheStyleOfATemplateIsResolvedOncePerDescription),
    TEST_CASE(FontsAreNamedAndProvidedByTheHost),
    TEST_CASE(StyleErrorsInAViewHaveTheirPointers),
    TEST_CASE(MultipleClassesAndTheStyleOfAWindow),
};

} // namespace

int main()
{
    return RunTests("style_test", g_Tests);
}
