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

// Private header: what ItemsControl and ListBox share. A control that shows a list with a template derives from ItemsHost_t.

#include <OverlayUi/Collection.h>
#include <OverlayUi/Control.h>
#include <OverlayUi/ControlRegistry.h>
#include <OverlayUi/Value.h>
#include <OverlayUi/ViewLoader.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace OverlayUi::Details
{

// A control that shows the elements of a list (`Items`) with a template (`ItemTemplate`): one instance of the template per element.
//
// Instances
// ---------
// An instance is the Control_t tree that ControlDesc_t::Instantiate() makes from the template, kept for as long as its element is in the list and drawn.
// The instance of an element is found by the *stable key* of the element (IList_t::KeyAt), never by its index: when the list changes (an insertion
// at the front, a removal), the instances stay with their elements, and so does what the user typed or toggled in them. The key is also the ImGui
// identifier of the instance (PushID), so the state ImGui keeps for a widget follows the element too.
// Every frame the control reads the list again: Count() first (where a list resynchronizes), then KeyAt(i) and At(i) of the elements it draws, and draws
// each instance with the data context WithSelf(element). The pointer At(i) gives is only valid until the container is modified: nothing is kept from a
// frame to the next except the key. A command that changes the container while an element is being drawn ends the pass of that frame (the indices
// and the elements are stale); the next frame starts again.
// The instances of the elements that were not drawn in a frame are destroyed at the end of it: an element that left the list (its state with it), and,
// when the list is clipped, an element that is off screen.
//
// Clipping
// --------
// `ItemHeight` > 0 says that every element takes that many pixels (spacing included): the control then makes each element take exactly that, and above
// `ClipThreshold` elements, it only draws those that are visible (ImGuiListClipper) and so only instantiates them. A std::map gives its element at an
// index in O(index): for a large list use a std::vector.
// Without ItemHeight, a vertical list of more than `ClipThreshold` elements is clipped with the heights of the last frame: every instance remembers how
// far it moved the cursor when it was drawn (its span: 0 for an element that is not Visible), and an element whose span lies outside the clip rectangle
// of the window is not drawn (nothing of it is read, not even At()): the cursor moves by its span instead, so the scrollbar and the elements below keep
// their place. Its instance stays, with its state. An element without an instance or a span yet is drawn, as are, each frame, a few hidden ones in
// turn (a 16th of the list, at least 4): a span that changed out of sight (a filter, a longer text) is corrected within 16 frames.
// ImGui truncates positions toward zero, so with fractional sizes the same element advances the cursor a few pixels more or less depending on where it
// starts. Measured at a positive ordinate, an element always takes the same: a span that differs by less than half a line is kept. Measured at a
// negative one (above a window scrolled past the top of the screen), only an element that appears or disappears changes its span. In both cases an
// element whose span stays is made to take exactly that, so that the list and its scrollbar do not shake while its elements are measured again.
//
// State
// -----
// SaveState / RestoreState carry the state of the named controls of the instances, each under the key of its element:
// "<key>/<control name>/<entry>" (the key is "i12" for the integer 12 and "s..." for a string, escaped). State restored for an element that is not drawn
// yet (RestoreState is called on a new view before its first frame) waits until its instance is created.
//
// Errors
// ------
// An exception of the list (Count, KeyAt, At), a key that is not an Int or a String, a duplicate key and a template that cannot be instantiated are
// reported once (ReportUiError), then not again until a pass without that error.
class ItemsHost_t : public Control_t
{
  public:
    ~ItemsHost_t() override;

    void ForEachChild(const BindingContext_t &ownContext, const ChildVisitor_t &visitor) const override;
    void SaveState(ControlState_t &state) const override;
    void RestoreState(const ControlState_t &state) override;

  protected:
    // What an element is drawn with.
    struct Instance_t
    {
        std::unique_ptr<Control_t> Control;
        uint64_t LastSeen = 0;    // The pass (frame) that drew it.
        size_t LastIndex  = 0;    // Its index in that pass.
        float Height      = 0.0f; // Set by the control that draws it (ListBox): the height of the instance in the last frame.
        float Span        = 0.0f;  // Vertical advance of the cursor the last time it was drawn, spacing included (0: drew nothing). Variable clipping.
        bool Measured     = false; // Span is known.
        bool Reliable     = false; // Span was measured at a positive ordinate, where it does not depend on the place of the element.
    };

    struct Element_t
    {
        const DrawContext_t &ListContext; // The context of the control (where its own properties are read).
        const DrawContext_t &Context;     // The context of the instance: WithSelf(element).
        size_t Index;
        const Value_t &Key;
        const Value_t &Value; // The element: a ViewModel (borrowed) or a scalar.
        Instance_t &Instance;
    };

    // Declares Items, ItemTemplate, ItemHeight and ClipThreshold on C (a class derived from ItemsHost_t). Call it first in `Declare`.
    template <typename C>
    static void DeclareItems(ControlTypeBuilder_t<C> &type)
    {
        type.Property("Items", static_cast<Bound_t<Value_t> C::*>(&ItemsHost_t::_Items)).Required().Describe("The list to show: a binding to a list of the data context");
        type.Template("ItemTemplate", static_cast<std::shared_ptr<const ControlDesc_t> C::*>(&ItemsHost_t::_ItemTemplate))
            .Required()
            .Describe("The control instantiated for each element; its data context is the element");
        type.Property("ItemHeight", static_cast<float C::*>(&ItemsHost_t::_ItemHeight))
            .Default(0.0f)
            .Describe("Pixels taken by one element, spacing included; 0: not fixed. Needed to draw only the visible elements of a long list");
        type.Property("ClipThreshold", static_cast<int C::*>(&ItemsHost_t::_ClipThreshold))
            .Default(64)
            .Describe("Above this many elements, a vertical list draws only the visible ones (by ItemHeight, or by the heights of the last frame)");
    }

    // Called once per frame, after the list was read, before the first element. `count` is List.Count().
    virtual void OnBeginElements(const DrawContext_t &listContext, const IList_t &list, size_t count);

    // Draws the element (its instance) under its key. The ImGui identifier of the key is pushed.
    virtual void OnDrawElement(const Element_t &element) = 0;

    // Draws the elements of `Items` (inside the control's own ImGui item or group). `horizontal`: one line, no clipping.
    void DrawElements(const DrawContext_t &context, bool horizontal);

    float FixedItemHeight() const { return _ItemHeight; }

  private:
    enum LatchKind_e
    {
        kListFailed,
        kNotAList,
        kBadKey,
        kDuplicateKey,
        kInstantiateFailed,
        kLatchCount,
    };

    struct Latch_t
    {
        bool Reported = false; // Reported and the error is still there.
        bool Hit      = false; // Seen in the current pass.
    };

    using Instances_t = std::map<Value_t, Instance_t, ListKeyLess_t>;

    void _Fail(LatchKind_e kind, const std::string &what);
    void _EndPass();
    Instance_t *_InstanceFor(const Value_t &key);
    // `variable`: the list is clipped by the heights of the last frame (_DrawVariable), which _DrawAt measures and holds.
    bool _DrawAt(const DrawContext_t &context, const IList_t &list, size_t count, size_t index, bool horizontal, bool &drawnAny, bool variable = false);
    bool _DrawVariable(const DrawContext_t &context, const IList_t &list, size_t count, bool &drawnAny);
    void _ApplyPending(const Value_t &key, Control_t &instance);

    Bound_t<Value_t> _Items;
    std::shared_ptr<const ControlDesc_t> _ItemTemplate;
    float _ItemHeight  = 0.0f;
    int _ClipThreshold = 64;

    Instances_t _Instances;
    uint64_t _Pass       = 0;
    size_t _RefreshFirst = 0; // Variable clipping: the first of the hidden elements measured again in the next frame (round robin).
    Latch_t _Latches[kLatchCount];
    std::vector<std::pair<std::string, Value_t>> _Pending; // Restored state of elements without an instance yet: "<key>/<name>/<entry>".
};

} // namespace OverlayUi::Details
