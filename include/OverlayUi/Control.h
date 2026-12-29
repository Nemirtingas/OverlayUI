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
#include <OverlayUi/ImGui.h>
#include <OverlayUi/Value.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Controls
// --------
// A Control_t is a node of the tree of a view: it draws itself with Dear ImGui (immediate mode) on every frame, reading its bound properties again
// (there is no change notification). Controls are never parsed from JSON by themselves: their properties are members (Bound_t<T> for a bindable value,
// a plain type for a literal) that a table declared by the control type fills (ControlRegistry.h). The loader (ViewLoader.h) validates a document
// against these tables once, into a ControlDesc_t, and instantiates the controls from it.
//
// What every control has (the base properties, declared for all types):
//  - Name:        an identifier, unique in its name scope (the view, or one instance of a template). It gives the ImGui identifier of the control and the
//                 key of its state when a view is replaced (SaveState / RestoreState). Literal only.
//  - Class:       the style classes, separated by spaces: what the `.name` selectors of the style sheets match (Style.h). Literal only.
//  - Style:       an inline style: an object of style declarations, the highest layer of the cascade (Style.h). Literal only.
//  - Visible:     bindable bool (default true). An invisible control is not drawn at all (nor its children) and has an empty LastRect.
//  - DataContext: bindable value. When given, it replaces the data context (`Self`) of the control and of its descendants (BindingContext_t::WithSelf).
//                 It is evaluated in the context of the parent. At the root of a view it also becomes `Root`.
//
// Drawing (Draw, not virtual)
// ---------------------------
//  1. The data context: the parent's, or WithSelf(DataContext).
//  2. Visible: false → nothing is drawn, LastRect is cleared, Draw returns false.
//  3. ImGui identifier: PushID(Name) when the control is named, otherwise an instance-specific identifier. Two controls with the same label
//     never share an identifier. (A template instance is pushed by its owner, under the stable key of its element.)
//  4. Style: the style of the control (Style.h) is pushed (PushStyleColor / PushStyleVar / PushFont) by a StyleScope_t, so that it is popped on every way
//     out. It is inherited by the descendants, which are drawn inside it. An invisible control never reaches this point: it pushes nothing.
//  5. OnDraw (virtual): the control draws itself and its children (DrawChild / Children()).
//  6. LastRect: what OnDraw set with SetLastRect, otherwise the rectangle of the last ImGui item (ImGui::GetItemRectMin/Max): right for a control
//     that draws one item, or one group (BeginGroup/EndGroup). A control that draws no item, or a window, calls SetLastRect.
//  7. The style is popped, then PopID.
// An exception thrown by OnDraw (the code of the host, for its own controls) is caught: the ImGui stacks are restored to their state before OnDraw
// (ImGui's error recovery, taken after the style was pushed), and the exception is reported once (ReportUiError), until the control draws without throwing
// again.
//
// Commands (DrawContext_t::Defer)
// -------------------------------
// A control that runs a command because of the user (Button, MenuItem, the double click of a ListBox, the Enter of a TextBox) does not run it while it
// draws: it hands it to the context (`context.Defer(...)`), and View_t::Draw runs it once the whole view has been drawn, in the same frame. The model
// may then change anything (a push_back that reallocates a list the view is walking, the removal of the element being drawn) without a control that
// is still reading it finding a ViewModel that is gone. The commands run in the order they were deferred. The values a deferred command captures are
// borrowed from the model like any Value_t (the command, a ViewModel as parameter): they stay valid because nothing changes the model between the
// click and the end of the draw, but the first command of a frame may invalidate those of the next, so a command must not keep its parameter.
//
// Threads: everything runs in the UI queue (the view asserts it), creation and destruction included.

namespace OverlayUi
{

class ControlDesc_t;
class ControlType_t;
class Control_t;
class StyleScope_t;
class StyleSheet_t;
class View_t;

namespace Details
{
struct ControlAccess_t;
}

// A screen rectangle, in ImGui coordinates (pixels, origin at the top left of the display).
struct Rect_t
{
    ImVec2 Min = ImVec2(0.0f, 0.0f);
    ImVec2 Max = ImVec2(0.0f, 0.0f);

    float Width() const { return Max.x - Min.x; }
    float Height() const { return Max.y - Min.y; }
    bool IsEmpty() const { return Width() <= 0.0f || Height() <= 0.0f; }
    ImVec2 Center() const { return ImVec2((Min.x + Max.x) * 0.5f, (Min.y + Max.y) * 0.5f); }
    bool Contains(const ImVec2 &point) const { return point.x >= Min.x && point.y >= Min.y && point.x < Max.x && point.y < Max.y; }
};

// The actions that the controls of a view asked to run after it was drawn (DrawContext_t::Defer). Owned by View_t::Draw, which runs them (Run) at the
// end of the draw; UI queue only. An exception of an action is caught and reported (ReportUiError), the next ones run.
class DeferredActions_t
{
  public:
    using Action_t = std::function<void()>;

    void Add(Action_t action);

    // Runs the actions in order, including those added while it runs, and forgets them.
    void Run();

    bool IsEmpty() const { return _Actions.empty(); }

  private:
    std::vector<Action_t> _Actions;
};

// What a control receives to draw: the binding context of the control (its data context, the parent's, the root and the ViewModel registry) and the
// identity of the view. Cheap to copy; a control that changes the data context of a child builds another one (WithSelf). Valid for the frame only.
class DrawContext_t
{
  public:
    // `viewId` must outlive the context (it is a view into the id of the View_t). `globalStyles` (the sheet of the host, Style.h) is not owned: it must
    // outlive the frame; null: no global sheet. `deferred` (not owned, may be null) takes the actions of Defer.
    explicit DrawContext_t(BindingContext_t binding, std::string_view viewId = {}, const StyleSheet_t *globalStyles = nullptr, DeferredActions_t *deferred = nullptr)
        : _Binding(std::move(binding))
        , _ViewId(viewId)
        , _GlobalStyles(globalStyles)
        , _Deferred(deferred)
    {
    }

    const BindingContext_t &Binding() const { return _Binding; }

    // The id of the view being drawn: a window uses it in its ImGui name, so that two views can have windows of the same title.
    std::string_view ViewId() const { return _ViewId; }

    // The global style sheet of the host, under the styles of the view (null: none). The controls use it through ControlDesc_t::EffectiveStyle.
    const StyleSheet_t *GlobalStyles() const { return _GlobalStyles; }

    // The context of a child whose data context is `self` (the element of a list for a template instance): Parent becomes the current Self.
    DrawContext_t WithSelf(Value_t self) const
    {
        auto copy     = *this;
        copy._Binding = _Binding.WithSelf(std::move(self));
        return copy;
    }
    DrawContext_t WithBinding(BindingContext_t binding) const
    {
        auto copy     = *this;
        copy._Binding = std::move(binding);
        return copy;
    }
    DrawContext_t WithItemScope() const
    {
        auto copy    = *this;
        copy._InItem = true;
        return copy;
    }
    bool InItemScope() const { return _InItem; }

    // Asks to run `action` after the view has been drawn, in the same frame (see "Commands" above). A context that was not made by View_t::Draw (a test
    // that draws a control by itself) has nowhere to put it: the action then runs at once, and a throwing one is reported.
    void Defer(DeferredActions_t::Action_t action) const;

  private:
    BindingContext_t _Binding;
    std::string_view _ViewId;
    const StyleSheet_t *_GlobalStyles;
    DeferredActions_t *_Deferred;
    bool _InItem = false;
};

// The state of a control that must survive the replacement of its view (passe 3): a few named values that the user changed (a window closed, a tab
// selected, a text being typed). Owned values only: no list, ViewModel or command (they are borrowed for a frame).
class ControlState_t
{
  public:
    void Set(std::string key, Value_t value);
    const Value_t *Find(std::string_view key) const;
    bool IsEmpty() const { return _Entries.empty(); }
    const std::vector<std::pair<std::string, Value_t>> &Entries() const { return _Entries; }

  private:
    std::vector<std::pair<std::string, Value_t>> _Entries;
};

// The value of one property, read for a tool or a test (View_t::Snapshot, the DumpViewTree of passe 3).
struct PropertySnapshot_t
{
    std::string Name;
    Value_t Value; // What the control would draw. Borrowed values (a list, a ViewModel) follow the rules of Value_t. A size is a String "[w, h]".
    bool IsBound = false;
    std::string Binding; // The binding in the short form, when bound.
    BoundStatus_e Status = BoundStatus_e::Literal;
};

// A control and its descendants, read for a tool or a test. Values are read again (the getters of the host run): UI queue only, use it in the task.
struct ControlSnapshot_t
{
    std::string Type;
    std::string Name;
    std::string Class;
    std::string Origin; // JSON pointer of the control in its document.
    bool Visible       = true;
    int LastDrawnFrame = -1; // Control_t::LastDrawnFrame().
    Rect_t LastRect;
    std::vector<PropertySnapshot_t> Properties; // Declaration order, then the free properties; the value properties only (not Name, Class, the content).
    std::vector<ControlSnapshot_t> Children;
};

class Control_t
{
  public:
    // A child and the binding context of its parent (the one it computes its own from).
    using ChildVisitor_t = std::function<void(const Control_t &child, const BindingContext_t &parentContext)>;

    Control_t();
    virtual ~Control_t();

    Control_t(const Control_t &)            = delete;
    Control_t &operator=(const Control_t &) = delete;

    // ----- Identity ---------------------------------------------------------------------------------------------------------------------

    // The type the control was created as. Only valid for a control created by the loader (ControlDesc_t::Instantiate).
    const ControlType_t *Type() const;
    // The registered name of the type ("Window"); empty when there is no type.
    const std::string &TypeName() const;
    const std::string &Name() const;
    const std::string &StyleClass() const;
    // The JSON pointer of the control in its document ("/Content/Children/2").
    const std::string &Origin() const;
    // Stable for this instance only, so unnamed controls start fresh after replacement.
    const std::string &InstanceId() const { return _InstanceId; }
    // The validated description the control was instantiated from (shared with the other instances of a template).
    const ControlDesc_t *Description() const { return _Desc.get(); }

    // ----- Tree ---------------------------------------------------------------------------------------------------------------------------

    Control_t *Parent() const { return _Parent; }
    // The content slot the control was placed in by its parent (the order of the content properties of the parent type: "Content" or "Children"
    // is slot 0); kNoSlot for the root and for a template instance.
    static constexpr size_t kNoSlot = static_cast<size_t>(-1);
    size_t Slot() const { return _Slot; }
    // The position in the children of the parent (the ImGui identifier of an unnamed control).
    size_t IndexInParent() const { return _Index; }

    // The children created from the content properties, in document order (all slots).
    const std::vector<std::unique_ptr<Control_t>> &Children() const { return _Children; }

    // Visits the children with the binding context of this control. The default visits Children(); a control that owns other controls (the instances of
    // a template) overrides it to visit them too, with their data context, so that snapshots and tools see them.
    virtual void ForEachChild(const BindingContext_t &ownContext, const ChildVisitor_t &visitor) const;

    // The first control named `name` in this control and its children (not in template instances: they are other name scopes). Null when absent.
    Control_t *FindByName(std::string_view name);

    // ----- Last frame ------------------------------------------------------------------------------------------------------------------------

    // The screen rectangle of the control in the last frame that drew it; empty when it was invisible. For tests and tools (aim the mouse at it).
    // It is only current when LastDrawnFrame() is the current frame: a control that was not reached (a collapsed window, an invisible parent) keeps
    // the rectangle of the last frame that drew it.
    const Rect_t &LastRect() const { return _LastRect; }
    // The ImGui frame count (ImGui::GetFrameCount) of the last frame that drew the control; -1 before, and after a frame found it invisible.
    int LastDrawnFrame() const { return _LastFrame; }

    // ----- Drawing (UI queue, inside an ImGui frame) ------------------------------------------------------------------------------------

    // Draws the control (see "Drawing" above). Returns false when it is invisible (nothing was drawn).
    bool Draw(const DrawContext_t &parentContext);

    // The binding context of this control from the one of its parent: the same one, or WithSelf(DataContext).
    BindingContext_t ContextFor(const BindingContext_t &parentContext) const;

    // Reads the control and its descendants (values bound again, from `parentContext`).
    ControlSnapshot_t Snapshot(const BindingContext_t &parentContext) const;
    // Reads only visibility, without evaluating other properties or descendants.
    bool IsVisible(const BindingContext_t &parentContext) const { return _Visible.Get(ContextFor(parentContext)); }

    // ----- State kept across a replacement of the view ---------------------------------------------------------------------------------

    // What the user changed in this control. The base saves "Visible" when the user changed a literal Visible (a window closed with its button). A
    // derived control calls the base and adds its own keys. Only named controls are saved (View_t::SaveState).
    virtual void SaveState(ControlState_t &state) const;
    virtual void RestoreState(const ControlState_t &state);

  protected:
    // Called once, after the properties and the children are set, before the first frame. May throw (the code of the host): the instantiation then
    // fails and the exception is reported.
    virtual void OnInitialized() {}

    // Draws the control. Called by Draw, inside the control's ImGui identifier, with the control's own binding context.
    virtual void OnDraw(const DrawContext_t &context) = 0;

    // The rectangle of this frame, for a control that draws no item or is a window. Call it from OnDraw.
    void SetLastRect(const Rect_t &rect);

    // Writes the Visible property: Set for a TwoWay binding, otherwise (a literal) the literal itself, so that the control stays closed (and the change
    // is part of the saved state). A OneWay or OneTime binding is not written (NotTwoWay): the source decides.
    BoundSetStatus_e WriteVisible(const DrawContext_t &context, bool visible);

    // Makes `instance` (the root of an instantiated template, owned by this control) a child of this control in the tree, outside the slots: its
    // Parent() is this control and its index 0. The owner pushes the ImGui identifier of the element (its stable key) before drawing it.
    void Adopt(Control_t &instance);

    // The style of the control pushed for the current OnDraw (null outside OnDraw, or when the control has none). A surface that is not the control
    // itself (a tooltip) is drawn under a ParentColorsScope_t(OwnStyle()) to take the colors of the control's container.
    const StyleScope_t *OwnStyle() const { return _OwnStyle; }

  private:
    friend class ControlDesc_t;
    friend class View_t;
    friend struct Details::ControlAccess_t;

    void _AddChild(std::unique_ptr<Control_t> child, size_t slot);
    void _ReportDrawFailure();

    std::shared_ptr<const ControlDesc_t> _Desc;
    const StyleScope_t *_OwnStyle = nullptr;
    Control_t *_Parent            = nullptr;
    size_t _Slot                  = kNoSlot;
    size_t _Index                 = 0;
    std::string _InstanceId;
    std::vector<std::unique_ptr<Control_t>> _Children;

    Bound_t<float> _Opacity = 1.0f;
    Bound_t<bool> _Visible  = true;
    Bound_t<Value_t> _DataContext;
    bool _VisibleChangedByUser = false;
    bool _IsViewRoot           = false;

    Rect_t _LastRect;
    int _LastFrame   = -1;
    bool _RectSet    = false;
    bool _DrawFailed = false;
};

} // namespace OverlayUi
