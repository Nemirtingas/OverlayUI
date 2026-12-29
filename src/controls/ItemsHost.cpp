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

#include "ItemsHost.h"
#include "../ImGuiInternal.h"

#include <OverlayUi/UiQueue.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <exception>

namespace OverlayUi::Details
{

namespace
{

// The text of the exception being handled. Call it from a catch block only.
std::string DescribeCurrentException()
{
    try
    {
        throw;
    }
    catch (const std::exception &e)
    {
        return e.what();
    }
    catch (...)
    {
        return "unknown exception";
    }
}

// "i12" or "s<text>" with '/' and '%' escaped: the key of an element in a saved state.
std::string EncodeKey(const Value_t &key)
{
    if (key.Type() == ValueType_e::Int)
        return "i" + std::to_string(key.AsInt());

    std::string text = "s";
    for (const char c : key.AsStringView())
    {
        if (c == '/')
            text += "%2F";
        else if (c == '%')
            text += "%25";
        else
            text += c;
    }
    return text;
}

bool StartsWith(const std::string &text, const std::string &prefix)
{
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

// The state of the named controls of an instance, under `prefix` ("<key>/").
void SaveTree(const Control_t &control, const std::string &prefix, ControlState_t &out)
{
    if (!control.Name().empty())
    {
        ControlState_t own;
        control.SaveState(own);
        for (const auto &entry : own.Entries())
            out.Set(prefix + control.Name() + "/" + entry.first, entry.second);
    }

    for (const auto &child : control.Children())
        SaveTree(*child, prefix, out);
}

// `entries` are "<control name>/<entry>" of one instance.
void RestoreTree(Control_t &control, const std::vector<std::pair<std::string, Value_t>> &entries)
{
    if (!control.Name().empty())
    {
        const std::string prefix = control.Name() + "/";
        ControlState_t state;
        for (const auto &entry : entries)
        {
            if (StartsWith(entry.first, prefix))
                state.Set(entry.first.substr(prefix.size()), entry.second);
        }
        if (!state.IsEmpty())
            control.RestoreState(state);
    }

    for (const auto &child : control.Children())
        RestoreTree(*child, entries);
}

// Pushes the ImGui identifier of an element key; returns how many identifiers were pushed.
int PushKeyId(const Value_t &key)
{
    if (key.Type() == ValueType_e::String)
    {
        const std::string_view text = key.AsStringView();
        ImGui::PushID(text.data(), text.data() + text.size());
        return 1;
    }

    const int64_t value = key.AsInt();
    ImGui::PushID(static_cast<int>(static_cast<int32_t>(value & 0xffffffff)));
    if (value == static_cast<int64_t>(static_cast<int32_t>(value & 0xffffffff)))
        return 1;

    ImGui::PushID(static_cast<int>(static_cast<int32_t>((value >> 32) & 0xffffffff)));
    return 2;
}

bool IsKey(const Value_t &key)
{
    return key.Type() == ValueType_e::Int || key.Type() == ValueType_e::String;
}

// Variable clipping: the hidden elements measured again in each frame, at least this many and a 16th of the list, so a span that changed out of sight is
// corrected within 16 frames.
constexpr size_t kRefreshPerFrame = 4;
constexpr size_t kRefreshDivisor  = 16;

// Puts the cursor of a vertical layout at the screen ordinate `y` (a whole pixel), as if an item had ended there. Dummy(0, 0) puts it at
// IM_TRUNC(cursor + item spacing), and IM_TRUNC rounds toward zero: aim at the middle of the pixel on the side that truncates to it (an element
// above a scrolled window has a negative ordinate). A plain Dummy(h) would lose or gain a pixel on fractional spacings.
void MoveCursorTo(float y)
{
    const float target = std::round(y);
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, target - ImGui::GetStyle().ItemSpacing.y + (target >= 0.0f ? 0.5f : -0.5f)));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

} // namespace

ItemsHost_t::~ItemsHost_t() = default;

void ItemsHost_t::OnBeginElements(const DrawContext_t &, const IList_t &, size_t)
{
}

void ItemsHost_t::_Fail(LatchKind_e kind, const std::string &what)
{
    Latch_t &latch = _Latches[kind];
    latch.Hit      = true;
    if (latch.Reported)
        return;

    latch.Reported      = true;
    std::string message = Origin().empty() ? std::string("(control)") : Origin();
    message += " (";
    message += TypeName();
    message += "): ";
    message += what;
    ReportUiError(message.c_str());
}

void ItemsHost_t::_EndPass()
{
    for (Latch_t &latch : _Latches)
    {
        if (!latch.Hit)
            latch.Reported = false;
        latch.Hit = false;
    }
}

ItemsHost_t::Instance_t *ItemsHost_t::_InstanceFor(const Value_t &key)
{
    const auto found = _Instances.find(key);
    if (found != _Instances.end())
        return &found->second;

    if (_ItemTemplate == nullptr)
        return nullptr;

    std::string error;
    std::unique_ptr<Control_t> control = _ItemTemplate->Instantiate(&error);
    if (control == nullptr)
    {
        _Fail(kInstantiateFailed, "cannot create an item: " + error);
        return nullptr;
    }

    Adopt(*control);
    _ApplyPending(key, *control);

    Instance_t instance;
    instance.Control = std::move(control);
    return &_Instances.emplace(key, std::move(instance)).first->second;
}

void ItemsHost_t::_ApplyPending(const Value_t &key, Control_t &instance)
{
    if (_Pending.empty())
        return;

    const std::string prefix = EncodeKey(key) + "/";
    std::vector<std::pair<std::string, Value_t>> mine;
    for (auto it = _Pending.begin(); it != _Pending.end();)
    {
        if (StartsWith(it->first, prefix))
        {
            mine.emplace_back(it->first.substr(prefix.size()), std::move(it->second));
            it = _Pending.erase(it);
        }
        else
        {
            ++it;
        }
    }

    if (!mine.empty())
        RestoreTree(instance, mine);
}

// Draws the element at `index`. Returns false when the pass must stop (the list changed while the element was drawn).
bool ItemsHost_t::_DrawAt(const DrawContext_t &context, const IList_t &list, size_t count, size_t index, bool horizontal, bool &drawnAny, bool variable)
{
    // An element that cannot be drawn still takes its place when every element has the same height (the clipper counts on it).
    const auto skip = [&]()
    {
        if (!horizontal && _ItemHeight > 0.0f)
            ImGui::Dummy(ImVec2(0.0f, (std::max)(_ItemHeight - ImGui::GetStyle().ItemSpacing.y, 0.0f)));
        return true;
    };

    Value_t key;
    Value_t element;
    try
    {
        key     = list.KeyAt(index);
        element = list.At(index);
    }
    catch (...)
    {
        _Fail(kListFailed, "reading the element " + std::to_string(index) + " of the list failed: " + DescribeCurrentException());
        return skip();
    }

    // A null element: the list could not give it (it reported why) or it is not there any more.
    if (element.IsNull())
        return skip();

    if (!IsKey(key))
    {
        _Fail(kBadKey, "the list gave no key (an Int or a String) for the element " + std::to_string(index));
        return skip();
    }

    Instance_t *instance = _InstanceFor(key);
    if (instance == nullptr)
        return skip();

    if (instance->LastSeen == _Pass)
    {
        _Fail(kDuplicateKey, "two elements of the list have the same key (the element " + std::to_string(index) + "): the keys must be unique");
        return skip();
    }
    instance->LastSeen  = _Pass;
    instance->LastIndex = index;

    if (horizontal && drawnAny)
        ImGui::SameLine();
    drawnAny = true;

    const DrawContext_t elementContext = context.WithSelf(element).WithItemScope();
    const bool fixedHeight             = !horizontal && _ItemHeight > 0.0f;
    const float startY                 = ImGui::GetCursorPosY();
    const float startScreenY           = ImGui::GetCursorScreenPos().y;
    ImGuiWindow *window                = ImGui::GetCurrentWindow();
    const float startMaxY              = window->DC.CursorMaxPos.y;

    const int pushed = PushKeyId(key);
    OnDrawElement(Element_t{context, elementContext, index, key, element, *instance});
    for (int i = 0; i < pushed; ++i)
        ImGui::PopID();

    if (fixedHeight)
    {
        // Every element takes exactly ItemHeight (the clipper positions the elements on that): fill what the instance left.
        const float missing = _ItemHeight - (ImGui::GetCursorPosY() - startY);
        if (missing > 0.0f)
        {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + missing - ImGui::GetStyle().ItemSpacing.y);
            ImGui::Dummy(ImVec2(0.0f, 0.0f));
        }
    }
    else if (variable)
    {
        // The span the element is skipped with in the next frames. ImGui truncates every position toward zero, so with fractional sizes (a scaled
        // theme) the same element advances the cursor a few pixels more or less depending on where it starts:
        //  - at a positive ordinate, positions are floored and start on whole pixels: the measure is the same wherever the element is. Within half a
        //    line, it is not a change of the element (the first measure may have been taken elsewhere);
        //  - at a negative ordinate (above a window scrolled past the top of the screen), positions are rounded up instead, and each control of the
        //    element can gain a pixel: more than half a line for a tall element. Such a measure only tells an element that appears or disappears
        //    (a filter); any other change waits for a measure at a positive ordinate.
        // A span that stays is what the element takes, its overflow included (the content size of the window), so that the elements below and the
        // scrollbar do not move each time an element is measured again.
        const float advance   = ImGui::GetCursorScreenPos().y - startScreenY;
        const float tolerance = (std::max)(ImGui::GetTextLineHeight() * 0.5f, 1.5f);
        const bool reliable   = startScreenY >= 0.0f;
        const bool shown      = advance > 0.0f;
        bool update           = !instance->Measured || shown != (instance->Span > 0.0f);
        if (reliable)
            update = update || !instance->Reliable || std::fabs(advance - instance->Span) > tolerance;
        if (update)
        {
            instance->Span     = advance;
            instance->Measured = true;
            instance->Reliable = reliable;
        }
        else if (advance != instance->Span)
        {
            MoveCursorTo(startScreenY + instance->Span);
            window->DC.CursorMaxPos.y = (std::max)(startMaxY, ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y);
        }
    }

    // A command or a setter changed the container: the indices (and the pointer At gave) are stale.
    return list.Count() == count;
}

// A vertical list without a fixed height: the elements outside the clip rectangle, by the span they took when last drawn, are skipped (see "Clipping").
// Returns false when the pass stopped early.
bool ItemsHost_t::_DrawVariable(const DrawContext_t &context, const IList_t &list, size_t count, bool &drawnAny)
{
    ImDrawList *drawList   = ImGui::GetWindowDrawList();
    const float margin     = ImGui::GetTextLineHeightWithSpacing();
    const float clipTop    = drawList->GetClipRectMin().y - margin;
    const float clipBottom = drawList->GetClipRectMax().y + margin;

    if (_RefreshFirst >= count)
        _RefreshFirst = 0;
    const size_t refreshEnd = _RefreshFirst + (std::max)(kRefreshPerFrame, count / kRefreshDivisor); // May pass count: the indices from 0 wrap below.

    float skipped     = 0.0f; // Spans skipped since the last element drawn, not yet given to ImGui.
    const auto settle = [&]()
    {
        if (skipped <= 0.0f)
            return;
        // Exactly the spans skipped: a pixel lost or gained here would move everything below, differently in each frame (the hidden elements
        // measured again split the skipped runs differently), and the list would shake.
        MoveCursorTo(ImGui::GetCursorScreenPos().y + skipped);
        skipped = 0.0f;
    };

    for (size_t index = 0; index < count; ++index)
    {
        const bool refresh = (index >= _RefreshFirst && index < refreshEnd) || index + count < refreshEnd;
        if (!refresh)
        {
            Instance_t *instance = nullptr;
            try
            {
                const Value_t key = list.KeyAt(index);
                const auto found  = IsKey(key) ? _Instances.find(key) : _Instances.end();
                if (found != _Instances.end())
                    instance = &found->second;
            }
            catch (...)
            {
                // Drawn below: _DrawAt reports it.
            }

            if (instance != nullptr && instance->Measured && instance->LastSeen != _Pass)
            {
                const float top = ImGui::GetCursorScreenPos().y + skipped;
                if (top > clipBottom || top + instance->Span < clipTop)
                {
                    instance->LastSeen  = _Pass;
                    instance->LastIndex = index;
                    skipped += instance->Span;
                    continue;
                }
            }
        }

        settle();
        if (!_DrawAt(context, list, count, index, false, drawnAny, true))
            return false;
    }
    settle();
    _RefreshFirst = refreshEnd;
    return true;
}

void ItemsHost_t::DrawElements(const DrawContext_t &context, bool horizontal)
{
    ++_Pass;

    struct PassGuard_t
    {
        ~PassGuard_t() { Host._EndPass(); }
        ItemsHost_t &Host;
    } guard{*this};

    const Value_t items = _Items.Get(context.Binding());
    const IList_t *list = items.AsList();
    if (list == nullptr)
    {
        if (!items.IsNull())
            _Fail(kNotAList, std::string("Items is a ") + ToString(items.Type()) + ", not a list");

        _Instances.clear(); // A missing list shows nothing: its elements are gone.
        return;
    }

    size_t count = 0;
    try
    {
        count = list->Count();
        OnBeginElements(context, *list, count);
    }
    catch (...)
    {
        // Keep the instances: the list is expected to work again, with the state of its elements.
        _Fail(kListFailed, "reading the list failed: " + DescribeCurrentException());
        return;
    }

    bool drawnAny = false;
    bool complete = true;

    const bool aboveThreshold = count > static_cast<size_t>((std::max)(_ClipThreshold, 0));
    const bool clipped        = !horizontal && _ItemHeight > 0.0f && aboveThreshold;
    if (!horizontal && _ItemHeight <= 0.0f && aboveThreshold)
    {
        complete = _DrawVariable(context, *list, count, drawnAny);
    }
    else if (clipped)
    {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>((std::min)(count, static_cast<size_t>(INT_MAX))), _ItemHeight);
        while (complete && clipper.Step())
        {
            for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
            {
                if (!_DrawAt(context, *list, count, static_cast<size_t>(index), horizontal, drawnAny))
                {
                    complete = false;
                    break;
                }
            }
        }
    }
    else
    {
        for (size_t index = 0; index < count; ++index)
        {
            if (!_DrawAt(context, *list, count, index, horizontal, drawnAny))
            {
                complete = false;
                break;
            }
        }
    }

    // The elements that were not drawn: gone (or, in a clipped list, off screen). A pass that stopped early did not see them all.
    if (complete)
    {
        for (auto it = _Instances.begin(); it != _Instances.end();)
        {
            if (it->second.LastSeen != _Pass)
                it = _Instances.erase(it);
            else
                ++it;
        }
    }
}

void ItemsHost_t::ForEachChild(const BindingContext_t &ownContext, const ChildVisitor_t &visitor) const
{
    Control_t::ForEachChild(ownContext, visitor);
    if (_Instances.empty())
        return;

    const Value_t items = _Items.Get(ownContext);
    const IList_t *list = items.AsList();
    if (list == nullptr)
        return;

    // In the order of the last frame. The element of an instance is looked up by its key (at its last index first): the list may have changed since.
    std::vector<const std::pair<const Value_t, Instance_t> *> ordered;
    for (const auto &entry : _Instances)
        ordered.push_back(&entry);
    std::sort(ordered.begin(), ordered.end(), [](const auto *left, const auto *right) { return left->second.LastIndex < right->second.LastIndex; });

    try
    {
        const size_t count = list->Count();
        for (const auto *entry : ordered)
        {
            Value_t element;
            if (entry->second.LastIndex < count && list->KeyAt(entry->second.LastIndex) == entry->first)
            {
                element = list->At(entry->second.LastIndex);
            }
            else
            {
                for (size_t index = 0; index < count && element.IsNull(); ++index)
                {
                    if (list->KeyAt(index) == entry->first)
                        element = list->At(index);
                }
            }

            if (!element.IsNull())
                visitor(*entry->second.Control, ownContext.WithSelf(element));
        }
    }
    catch (...)
    {
        // A list that throws has no children to show; the draw reports it.
    }
}

void ItemsHost_t::SaveState(ControlState_t &state) const
{
    Control_t::SaveState(state);

    for (const auto &entry : _Instances)
        SaveTree(*entry.second.Control, EncodeKey(entry.first) + "/", state);

    // What was restored for elements that were not drawn yet is still the user's state.
    for (const auto &entry : _Pending)
        state.Set(entry.first, entry.second);
}

void ItemsHost_t::RestoreState(const ControlState_t &state)
{
    Control_t::RestoreState(state);

    for (const auto &entry : state.Entries())
    {
        // "<i|s><key>/<name>/<entry>": the entries of the base and of the derived classes have no '/'.
        if (entry.first.size() > 1 && (entry.first[0] == 'i' || entry.first[0] == 's') && entry.first.find('/') != std::string::npos)
            _Pending.emplace_back(entry.first, entry.second);
    }

    for (const auto &entry : _Instances)
        _ApplyPending(entry.first, *entry.second.Control);
}

} // namespace OverlayUi::Details
