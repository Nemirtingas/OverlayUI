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

#include <OverlayUi/Binding.h>
#include <OverlayUi/Control.h>
#include <OverlayUi/ControlRegistry.h>
#include <OverlayUi/Value.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// The Custom control
// ------------------
// The way out for what the view language does not cover (a graph, the drawing of a gamepad, a level meter, a coloured log): a node
//
//     {"Type": "Custom", "Renderer": "Graph", "Color": "#00ff00", "Values": "{Binding FpsHistory}"}
//
// calls a C++ function that the host registered under the name "Graph" (CustomRendererRegistry_t), once per frame while the node is visible, with the data
// context of the node and its other members (its *free properties*: literals or bindings, read at every call like any bound property).
//
//     OverlayUi::CustomRendererRegistry_t renderers;
//     renderers.Register("Graph", [](const OverlayUi::CustomDrawContext_t &draw)
//     {
//         const OverlayUi::IList_t *values = draw.Get("Values").AsList();            // a bound list: borrowed, valid for this call only
//         const std::string color          = draw.Get("Color").AsString("#ffffff");
//         ImGui::PlotLines("##fps", ...);                                            // ImGui as usual: the function draws, the view lays out
//     });
//     OverlayUi::LoadOptions_t options;
//     options.CustomRenderers = &renderers;                                         // where UiHost_t will own it
//     OverlayUi::ViewLoader_t loader(controls, &converters, options);
//
// Rules
//  - A `Renderer` that is not registered is a loading error (InvalidValue, at the pointer of "Renderer"); a missing one is a MissingProperty error.
//    The draw function is looked up once, at compilation, and kept alive by the view: unregistering a renderer later does not break a loaded view.
//  - The control draws inside one ImGui group, so LastRect is the rectangle of everything the function drew; the function does not call
//    BeginGroup/EndGroup. Every ImGui identifier it pushes is under the identifier of the control (Name, or its index in the parent).
//  - The function must balance the ImGui stacks it uses, but an exception is survivable: the control catches it, ImGui's stacks are restored to what they
//    were before the call, the frame goes on, and the exception is reported once (with the pointer of the node, the type and the renderer) until
//    the function draws without throwing again.
//  - Everything runs in the UI queue, inside an ImGui frame, like the rest of the library; the registry asserts it.
//  - Free properties are literals (a boolean, a number, a string) or bindings. A literal array or object is refused (bind a list for a series; write a
//    colour or a size as a string). A TwoWay binding can be written back with CustomDrawContext_t::Set.
//  - A member that the renderer does not read is not an error: besides the base properties (Name, Class, Visible, DataContext, which always win) and
//    `Renderer`, every name is free. The price of free names is that a misspelled property of the node (`Visble`) is not caught by the loader.

namespace OverlayUi
{

class CustomDrawContext_t;

// A draw function: called with what the node knows. It does not return a value; errors are exceptions (caught by the control) or reports.
using CustomDraw_t = std::function<void(const CustomDrawContext_t &)>;

// What a draw function receives. Valid for the call only. Cheap: it only references the control and the frame's context.
class CustomDrawContext_t
{
  public:
    // `control`, `context` and `properties` must outlive this object (they belong to the frame being drawn).
    CustomDrawContext_t(const Control_t &control, const DrawContext_t &context, const FreeProperties_t &properties, const std::string &renderer)
        : _Control(control)
        , _Context(context)
        , _Properties(properties)
        , _Renderer(renderer)
    {
    }

    // The draw context of the node: the binding context (its data context first), and the id of the view.
    const DrawContext_t &Context() const { return _Context; }
    const BindingContext_t &Binding() const { return _Context.Binding(); }
    // The data context of the node (`Self`): usually a ViewModel (`AsViewModel()`), a list or a scalar. Borrowed, like every Value_t of this kind.
    const Value_t &DataContext() const { return _Context.Binding().Self; }

    // The node: its Name(), Origin(), LastRect() (the one of the last frame: this frame's is set when the function returns)...
    const Control_t &Control() const { return _Control; }
    // The name the node gave to its renderer ("Graph").
    const std::string &Renderer() const { return _Renderer; }

    // ----- Free properties --------------------------------------------------------------------------------------------------------------------

    const FreeProperties_t &Properties() const { return _Properties; }
    // True when the node has the member (even when its value is null or a binding that is unset).
    bool Has(std::string_view name) const { return _Properties.Find(name) != nullptr; }

    // The value now: the literal, or what the binding reads in the data context of the node (null for a member the node does not have, and for an
    // unset binding; a failing binding is reported once and gives its fallback). A list, a ViewModel or a command is borrowed for this call.
    Value_t Get(std::string_view name) const { return _Properties.Get(name, _Context.Binding()); }

    // Typed reads: the value converted with the rules of Value_t, or `fallback` when the member is absent or does not convert.
    bool GetBool(std::string_view name, bool fallback = false) const { return Get(name).AsBool(fallback); }
    int64_t GetInt(std::string_view name, int64_t fallback = 0) const { return Get(name).AsInt(fallback); }
    double GetDouble(std::string_view name, double fallback = 0.0) const { return Get(name).AsDouble(fallback); }
    std::string GetString(std::string_view name, std::string fallback = {}) const { return Get(name).AsString(std::move(fallback)); }

    // Writes back a member bound TwoWay (`{Binding Selected, Mode=TwoWay}`). NotBound for a literal or an absent member, NotTwoWay when the binding is
    // OneWay or OneTime.
    BoundSetStatus_e Set(std::string_view name, const Value_t &value) const { return _Properties.Set(name, _Context.Binding(), value); }

  private:
    const Control_t &_Control;
    const DrawContext_t &_Context;
    const FreeProperties_t &_Properties;
    const std::string &_Renderer;
};

// A registered renderer: a name and its draw function. Immutable; shared by the registry and by the views that use it.
class CustomRenderer_t
{
  public:
    CustomRenderer_t(std::string name, CustomDraw_t draw)
        : _Name(std::move(name))
        , _Draw(std::move(draw))
    {
    }

    const std::string &Name() const { return _Name; }
    const CustomDraw_t &Draw() const { return _Draw; }

  private:
    std::string _Name;
    CustomDraw_t _Draw;
};

// Renderer name -> draw function. Owned by the host (UiHost_t) and given to the loader with LoadOptions_t::CustomRenderers; it must outlive
// the loader. UI queue only. Not copyable.
class CustomRendererRegistry_t
{
  public:
    CustomRendererRegistry_t();
    ~CustomRendererRegistry_t();

    CustomRendererRegistry_t(const CustomRendererRegistry_t &)            = delete;
    CustomRendererRegistry_t &operator=(const CustomRendererRegistry_t &) = delete;

    // Registers `draw` under `name` (an identifier: letters, digits, '_'). Returns false, registers nothing and logs the reason when the name is not an
    // identifier or is taken, or when `draw` is empty.
    bool Register(std::string_view name, CustomDraw_t draw);

    // Removes a renderer. The views already loaded keep their draw function. False when absent.
    bool Unregister(std::string_view name);

    // The renderer registered under `name`, or null.
    std::shared_ptr<const CustomRenderer_t> Find(std::string_view name) const;

    // The registered names, in registration order.
    std::vector<std::string> Names() const;

  private:
    std::vector<std::shared_ptr<const CustomRenderer_t>> _Renderers;
};

} // namespace OverlayUi
