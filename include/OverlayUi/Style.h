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

#include <OverlayUi/Document.h>
#include <OverlayUi/ImGui.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Styles
// ------
// A style sheet in the manner of CSS, written in JSON (the same tree as a view, so another syntax only has to produce a DocValue_t). A sheet is an object
// whose members are rules: a selector (or several, separated by commas) and a block of declarations.
//
//     {
//       "*":             {"Text": "#e6e6e6", "FrameRounding": 3},
//       "Button":        {"Button": "#2d4f8a", "ButtonHovered": "#3a63a8", "FramePadding": [10, 5]},
//       "Button.danger": {"Button": "#8a2d2d", "ButtonHovered": "#a83a3a"},
//       "Text, .muted":  {"Text": "rgba(200, 200, 200, 0.6)", "Font": "Small"},
//       "#Send":         {"Opacity": 0.8}
//     }
//
// Selectors (no descendant selectors, no pseudo classes)
//   *              every control                      (specificity 0)
//   Button         the type of the control            (1)
//   .danger        a class of the control             (10)   the `Class` property is a list of classes separated by spaces
//   Button.danger  both                               (11)
//   #Send          the Name of the control            (100)
//
// Declarations (a block is an object: "Name": value). The names are those of ImGui, without the prefix, so that the documentation of ImGui applies:
//   - every color of ImGuiCol_ ("Text", "WindowBg", "Button", "ButtonHovered", "FrameBg", "Border"...): a color;
//   - every variable of ImGuiStyleVar_ except Alpha ("WindowPadding", "FramePadding", "ItemSpacing", "FrameRounding", "FrameBorderSize"...): a number, or
//     for a pair `[x, y]` (a single number gives both). Sizes, paddings and roundings are pixels and cannot be negative;
//   - "Opacity": 0 to 1, *multiplied* with the opacity of the enclosing styles (ImGuiStyleVar_Alpha);
//   - "Font": the name of a font that the host registered (FontRegistry_t); "FontSize": pixels, > 0 (the size of the base font, not scaled).
// A color is "#rgb", "#rgba", "#rrggbb", "#rrggbbaa", "rgb(r, g, b)" or "rgba(r, g, b, a)" (r, g, b from 0 to 255, a from 0 to 1), or "transparent".
// A value is always a literal: a binding is refused. DescribeStyleProperties() lists every name, for the tools.
//
// Where styles come from, and the cascade
//   1. the global sheet of the host (UiHost_t::SetGlobalStyles, hot reloaded from the disk by passe 3);
//   2. the `Styles` of the view: a member of the root object of the JSON, next to `Type` (a view-level property, like `ShowWhen`);
//   3. the `Style` property of the control: an inline block of declarations on a node, the highest layer.
// A layer overrides the previous one declaration by declaration, whatever the specificity: a type rule of the view beats a name rule of the global
// sheet. In a layer, the more specific selector wins (name over class over type, over `*`), and for the same specificity the later rule.
//
// Application. A control pushes its style (PushStyleColor / PushStyleVar / PushFont) before it draws and pops it after, in a scope that cannot be left
// unbalanced (StyleScope_t, also usable by a host control): the stacks of ImGui are back to what they were, whether the control left early, was invisible
// (it then pushes nothing) or threw. The style is *inherited*: the descendants of a control are drawn inside its pushes, as the colors and fonts of CSS are.
//
// Resolution. The rules of the view and the inline style are resolved when the view is compiled (ControlDesc_t::LocalStyle). The global sheet is
// resolved once per control description and per sheet, the first time a control of it is drawn after the sheet changed (ControlDesc_t::EffectiveStyle):
// a frame never matches rules. Replacing the global sheet therefore reaches the loaded views at their next frame, without reloading them.
//
// Threads: UI queue, except for what has no registry (a sheet without fonts can be made anywhere).

namespace OverlayUi
{

class StyleSheet_t;

// The name of the view-level property that holds the sheet of a view. A host adds it to LoadOptions_t::ViewProperties to enable it.
inline constexpr std::string_view kViewStylesProperty = "Styles";

// ----- Fonts ------------------------------------------------------------------------------------------------------------------------------

// Where a font is kept. Styles share the slot, not the font, so that a host that rebuilds its atlas (the renderer was reset) updates the font by name
// and every loaded style follows.
struct FontSlot_t
{
    ImFont *Font = nullptr;
};

// The fonts of the host, by name. The fonts belong to the host (its atlas): it registers them after it created them, updates them when the atlas is rebuilt
// (before the next frame) and removes them before it destroys them. UI queue only.
class FontRegistry_t
{
  public:
    FontRegistry_t();
    ~FontRegistry_t();

    FontRegistry_t(const FontRegistry_t &)            = delete;
    FontRegistry_t &operator=(const FontRegistry_t &) = delete;

    // Registers `font` as `name` (letters, digits and '_'), or replaces the font of that name: the views that use it use the new one from their next frame.
    // False (and logged) for an invalid name or a null font.
    bool Set(std::string_view name, ImFont *font);
    // The name is no longer a valid choice for a new style, and the styles that use it stop pushing a font. A later Set of the same name revives them.
    // False when the name was not registered.
    bool Remove(std::string_view name);
    // The font, or null.
    ImFont *Find(std::string_view name) const;
    // The slot of a registered name (null when not registered); what a style keeps.
    std::shared_ptr<FontSlot_t> FindSlot(std::string_view name) const;
    // The registered names, sorted.
    std::vector<std::string> Names() const;

  private:
    std::map<std::string, std::shared_ptr<FontSlot_t>, std::less<>> _Slots; // A removed font keeps its slot, with a null font.
};

// ----- Style_t -----------------------------------------------------------------------------------------------------------------------------

struct StyleColor_t
{
    ImGuiCol Index = 0;
    ImVec4 Value   = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
};

struct StyleVar_t
{
    ImGuiStyleVar Index = 0;
    ImVec2 Value        = ImVec2(0.0f, 0.0f); // A float variable uses x.
    bool IsVec2         = false;
};

// A set of declarations: what a rule, a block of the `Style` property or a resolution says. At most one entry per color and per variable.
struct Style_t
{
    std::vector<StyleColor_t> Colors;
    std::vector<StyleVar_t> Vars;
    std::optional<float> Opacity;     // 0 to 1: multiplied with the current ImGui alpha when pushed.
    std::shared_ptr<FontSlot_t> Font; // Null: the font is not changed.
    std::string FontName;             // The name Font was found under (diagnostics).
    std::optional<float> FontSize;    // > 0.

    bool IsEmpty() const { return Colors.empty() && Vars.empty() && !Opacity && Font == nullptr && !FontSize; }

    // Every declaration of `over` replaces the one of the same property here.
    void Merge(const Style_t &over);

    const StyleColor_t *FindColor(ImGuiCol index) const;
    const StyleVar_t *FindVar(ImGuiStyleVar index) const;

    // Compact JSON: {"Text":"#ff0000ff","WindowPadding":[8,4],"Opacity":0.5,"Font":"Small"}; for the tools and the tests.
    std::string Describe() const;
};

// Pushes a style on the ImGui stacks and pops exactly what it pushed, whatever way the scope is left. ImGui context current, inside a frame.
class StyleScope_t
{
  public:
    StyleScope_t() = default;
    ~StyleScope_t() { Pop(); }

    StyleScope_t(const StyleScope_t &)            = delete;
    StyleScope_t &operator=(const StyleScope_t &) = delete;

    // May be called several times; Pop() undoes all of them.
    void Push(const Style_t &style);
    // Pops what was pushed; does nothing the second time.
    void Pop();

    int ColorCount() const { return _Colors; }
    int VarCount() const { return _Vars; }
    int FontCount() const { return _Fonts; }

  private:
    friend class ParentColorsScope_t;

    // A color pushed by this scope and the value it had before: the color of the enclosing scope (the first push of an index, when pushed twice).
    struct PushedColor_t
    {
        ImGuiCol Index;
        ImVec4 Previous;
    };

    int _Colors = 0;
    int _Vars   = 0;
    int _Fonts  = 0;
    std::vector<PushedColor_t> _Pushed;
};

// Gives back, for its lifetime, the colors that a StyleScope_t replaced: what is drawn under it takes the colors of the enclosing scope. For a surface
// of a control that is not the control itself, a tooltip for instance: the text color of a button contrasts with the button, not with the tooltip. The
// scope pushes those colors (balanced, popped by the destructor) and must end before `scope` is popped. Null: does nothing.
class ParentColorsScope_t
{
  public:
    explicit ParentColorsScope_t(const StyleScope_t *scope);
    ~ParentColorsScope_t();

    ParentColorsScope_t(const ParentColorsScope_t &)            = delete;
    ParentColorsScope_t &operator=(const ParentColorsScope_t &) = delete;

  private:
    int _Colors = 0;
};

// ----- Colors -----------------------------------------------------------------------------------------------------------------------------

// Reads a color ("#rgb", "#rgba", "#rrggbb", "#rrggbbaa", "rgb(...)", "rgba(...)", "transparent"). False, `color` untouched, when invalid. Any thread.
bool TryParseColor(std::string_view text, ImVec4 &color);
// "#rrggbbaa". Any thread.
std::string FormatColor(const ImVec4 &color);

// ----- Selectors, rules, sheets --------------------------------------------------------------------------------------------------------

// What a rule is matched against: a control.
struct StyleTarget_t
{
    std::string_view Type;  // "Button".
    std::string_view Class; // The classes, separated by spaces (the Class property).
    std::string_view Name;
};

struct StyleSelector_t
{
    std::string Type;  // Empty: any.
    std::string Class; // Empty: any.
    std::string Name;  // Empty: any. When set, Type and Class are empty.

    int Specificity() const;
    bool Matches(const StyleTarget_t &target) const;
    // "Button.danger", "#Send", "*".
    std::string ToString() const;

    // Reads one selector (spaces around are ignored). False, with the reason in `error`, for anything but the forms above.
    static bool Parse(std::string_view text, StyleSelector_t &selector, std::string &error);
};

struct StyleRule_t
{
    std::vector<StyleSelector_t> Selectors; // The rule applies when one of them matches.
    Style_t Style;
    std::string Pointer; // The JSON pointer of the rule in its document.
};

struct StyleSheetResult_t
{
    std::shared_ptr<const StyleSheet_t> Sheet; // Null when refused.
    std::vector<LoadError_t> Errors;

    bool Ok() const { return Sheet != nullptr; }
    // The errors, one per line ("<pointer>: <message>").
    std::string ErrorText() const;
};

// Reads a block of declarations ("Text": "#fff", "FramePadding": [4, 2]...). The errors (unknown name, wrong kind, invalid color, unknown font, number out of
// range), each with the pointer of the value, are appended to `errors`; the search stops when it holds `maxErrors`. Empty when there was an error.
// `fonts` may be null: "Font" is then an error. UI queue when `fonts` is not null.
std::optional<Style_t> ParseStyleBlock(const DocValue_t &block, const FontRegistry_t *fonts, std::string_view pointer, std::vector<LoadError_t> &errors, size_t maxErrors = 50);

// The names of the declarations, their kind and their limits, as JSON: {"Properties":[{"Name":"Text","Type":"Color"},{"Name":"FramePadding","Type":"Vec2","Min":0}, ...]}.
std::string DescribeStyleProperties();

// An immutable style sheet. Made by Parse / FromDocument, shared by pointer.
class StyleSheet_t
{
  public:
    // Reads a JSON text (limits as for a view). The sheet is all or nothing: one error refuses it.
    static StyleSheetResult_t Parse(std::string_view json, const FontRegistry_t *fonts = nullptr, const LoadLimits_t &limits = {});
    // Reads a document: its root is the sheet. `pointer` is the JSON pointer of that root in the document it belongs to ("/Styles" for a view): the errors
    // carry it as a prefix.
    static StyleSheetResult_t FromDocument(const DocValue_t &document, const FontRegistry_t *fonts = nullptr, std::string_view pointer = {}, size_t maxErrors = 50);

    StyleSheet_t(const StyleSheet_t &)            = delete;
    StyleSheet_t &operator=(const StyleSheet_t &) = delete;

    // A number that identifies this sheet in the process (never 0, never reused): what a cache of resolutions is keyed by.
    uint64_t Id() const { return _Id; }
    const std::vector<StyleRule_t> &Rules() const { return _Rules; }

    // The declarations that apply to `target`, merged in cascade order (specificity, then document order).
    Style_t Resolve(const StyleTarget_t &target) const;
    // How many times Resolve ran (the tests check that a frame does not).
    uint64_t ResolveCount() const { return _ResolveCount.load(std::memory_order_relaxed); }

    // {"Rules":[{"Selector":"Button.danger","Specificity":11,"Style":{...}}, ...]}.
    std::string Describe() const;

  private:
    StyleSheet_t();

    uint64_t _Id;
    std::vector<StyleRule_t> _Rules;
    mutable std::atomic<uint64_t> _ResolveCount{0};
};

} // namespace OverlayUi
