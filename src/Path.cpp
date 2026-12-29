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

#include <OverlayUi/Path.h>

#include "Names.h"

#include <limits>
#include <utility>

namespace OverlayUi
{

namespace
{

constexpr std::string_view kCountMember = "Count";

PathParseResult_t Fail(std::string error, size_t position)
{
    PathParseResult_t result;
    result.Ok       = false;
    result.Error    = std::move(error);
    result.Position = position;
    return result;
}

std::string Describe(char c)
{
    if (c >= 0x20 && c < 0x7f)
        return std::string("'") + c + "'";
    return "a non printable character";
}

// What the walk knows of the exceptions of the lists of the host (see Path_t::_ListFailing).
struct ListFailure_t
{
    bool Reported = false; // An exception was reported by a previous walk and nothing has succeeded since: do not report it again.
    bool Threw    = false; // A list threw during this walk.
};

// Applies one segment to `current`. `out` is only set when the result is Ok.
PathStatus_e Step(const Value_t &current, PathSegmentKind_e kind, std::string_view name, size_t index, Value_t &out, ListFailure_t &failure)
{
    switch (current.Type())
    {
        case ValueType_e::Null: return PathStatus_e::NullValue;

        case ValueType_e::ViewModel:
        {
            if (kind != PathSegmentKind_e::Member)
                return PathStatus_e::NotAnObject; // A ViewModel has no elements.

            GetResult_t result = current.AsViewModel()->Get(name);
            switch (result.Status)
            {
                case Status_e::Ok: out = std::move(result.Value); return PathStatus_e::Ok;
                case Status_e::Unknown: return PathStatus_e::UnknownMember;
                default: return PathStatus_e::Failed;
            }
        }

        case ValueType_e::List:
        {
            const IList_t *list = current.AsList();
            try
            {
                if (kind == PathSegmentKind_e::Member)
                {
                    if (name != kCountMember)
                        return PathStatus_e::UnknownMember;

                    out = Value_t(list->Count());
                    return PathStatus_e::Ok;
                }

                // Count() first: it is where a list resynchronizes (Collection.h).
                if (index >= list->Count())
                    return PathStatus_e::IndexOutOfRange;

                out = list->At(index);
                return PathStatus_e::Ok;
            }
            catch (...)
            {
                // A binding is resolved on every frame: reported the first time, then not again until the list works.
                failure.Threw = true;
                if (!failure.Reported)
                {
                    failure.Reported = true;
                    Details::ReportCurrentUiException();
                }
                return PathStatus_e::Failed;
            }
        }

        default: return PathStatus_e::NotAnObject;
    }
}

} // namespace

const char *ToString(PathStatus_e status) noexcept
{
    switch (status)
    {
        case PathStatus_e::Ok: return "Ok";
        case PathStatus_e::UnknownMember: return "UnknownMember";
        case PathStatus_e::IndexOutOfRange: return "IndexOutOfRange";
        case PathStatus_e::NotAnObject: return "NotAnObject";
        case PathStatus_e::NullValue: return "NullValue";
        case PathStatus_e::NotAMember: return "NotAMember";
        case PathStatus_e::Failed: return "Failed";
    }
    return "Failed";
}

// ----- Path_t --------------------------------------------------------------------------------------------------------------------------

PathParseResult_t Path_t::Parse(std::string_view text)
{
    Path_t path;
    path._Text.assign(text);

    if (text.empty() || text == ".")
    {
        PathParseResult_t result;
        result.Ok   = true;
        result.Path = std::move(path);
        return result;
    }

    const size_t size = text.size();
    size_t position   = 0;

    // The first element is a name or an index; the following ones come after a '.' (a name) or directly after a segment (an index).
    bool expectName = true;
    bool first      = true;

    while (true)
    {
        Segment_t segment;

        if (text[position] == '[' && (first || !expectName))
        {
            ++position; // '['
            const size_t digits = position;
            size_t value        = 0;
            while (position < size && text[position] >= '0' && text[position] <= '9')
            {
                const size_t digit = static_cast<size_t>(text[position] - '0');
                if (value > ((std::numeric_limits<size_t>::max)() - digit) / 10)
                    return Fail("the index is too large", digits);

                value = value * 10 + digit;
                ++position;
            }

            if (position == digits)
                return Fail(position < size ? "expected a digit after '[', found " + Describe(text[position]) : std::string("expected a digit after '['"), position);

            if (position >= size || text[position] != ']')
                return Fail(position < size ? "expected ']', found " + Describe(text[position]) : std::string("expected ']'"), position);

            segment.Kind   = PathSegmentKind_e::Index;
            segment.Offset = digits;
            segment.Length = position - digits;
            segment.Index  = value;
            ++position; // ']'
        }
        else if (Details::IsNameStart(text[position]))
        {
            const size_t start = position;
            while (position < size && Details::IsNameChar(text[position]))
                ++position;

            segment.Kind   = PathSegmentKind_e::Member;
            segment.Offset = start;
            segment.Length = position - start;
        }
        else
        {
            if (!first && expectName)
                return Fail("expected a member name after '.', found " + Describe(text[position]), position);
            return Fail("expected a member name or '[', found " + Describe(text[position]), position);
        }

        path._Segments.push_back(segment);
        first = false;

        if (position >= size)
            break;

        if (text[position] == '.')
        {
            ++position;
            expectName = true;
            if (position >= size)
                return Fail("expected a member name after '.'", position);
        }
        else if (text[position] == '[')
        {
            expectName = false;
        }
        else
        {
            return Fail("unexpected " + Describe(text[position]), position);
        }
    }

    PathParseResult_t result;
    result.Ok   = true;
    result.Path = std::move(path);
    return result;
}

std::string_view Path_t::SegmentName(size_t segment) const
{
    const Segment_t &data = _Segments[segment];
    if (data.Kind != PathSegmentKind_e::Member)
        return {};
    return std::string_view(_Text).substr(data.Offset, data.Length);
}

bool operator==(const Path_t &left, const Path_t &right)
{
    if (left._Segments.size() != right._Segments.size())
        return false;

    for (size_t i = 0; i < left._Segments.size(); ++i)
    {
        if (left._Segments[i].Kind != right._Segments[i].Kind)
            return false;

        if (left._Segments[i].Kind == PathSegmentKind_e::Member ? left.SegmentName(i) != right.SegmentName(i) : left._Segments[i].Index != right._Segments[i].Index)
            return false;
    }
    return true;
}

PathResult_t Path_t::_Walk(const Value_t &root, size_t segmentCount) const
{
    AssertInAnyUiQueue();

    PathResult_t result;
    ListFailure_t failure;
    failure.Reported = _ListFailing;

    // `current` points to the root or to `holder`: no copy of the values on the way (a String root or a String member would allocate).
    const Value_t *current = &root;
    Value_t holder;

    for (size_t i = 0; i < segmentCount; ++i)
    {
        const Segment_t &segment = _Segments[i];

        Value_t next;
        const PathStatus_e status = Step(*current, segment.Kind, SegmentName(i), segment.Index, next, failure);
        if (status != PathStatus_e::Ok)
        {
            // A walk that did not meet a throwing list (it succeeded, or failed otherwise: unknown member...) ends the failure.
            _ListFailing         = failure.Threw;
            result.Status        = status;
            result.FailedSegment = i;
            return result;
        }

        holder  = std::move(next);
        current = &holder;
    }

    _ListFailing = false;
    if (current == &root)
        result.Value = root;
    else
        result.Value = std::move(holder);
    return result;
}

PathResult_t Path_t::Resolve(const Value_t &root) const
{
    return _Walk(root, _Segments.size());
}

PathResult_t Path_t::Resolve(ViewModel_t &root) const
{
    return _Walk(Value_t::FromViewModel(&root), _Segments.size());
}

PathTarget_t Path_t::ResolveTarget(const Value_t &root) const
{
    AssertInAnyUiQueue();

    PathTarget_t target;

    if (_Segments.empty() || _Segments.back().Kind != PathSegmentKind_e::Member)
    {
        target.Status        = PathStatus_e::NotAMember;
        target.FailedSegment = _Segments.empty() ? 0 : _Segments.size() - 1;
        return target;
    }

    const size_t last   = _Segments.size() - 1;
    PathResult_t parent = _Walk(root, last);
    if (!parent.Ok())
    {
        target.Status        = parent.Status;
        target.FailedSegment = parent.FailedSegment;
        return target;
    }

    switch (parent.Value.Type())
    {
        case ValueType_e::ViewModel:
            target.Owner  = parent.Value.AsViewModel();
            target.Member = SegmentName(last);
            return target;

        case ValueType_e::Null: target.Status = PathStatus_e::NullValue; break;
        case ValueType_e::List: target.Status = PathStatus_e::NotAMember; break; // `Items.Count`: a member of a list is not writable.
        default: target.Status = PathStatus_e::NotAnObject; break;
    }
    target.FailedSegment = last;
    return target;
}

PathTarget_t Path_t::ResolveTarget(ViewModel_t &root) const
{
    return ResolveTarget(Value_t::FromViewModel(&root));
}

PathSetResult_t Path_t::Set(const Value_t &root, const Value_t &value) const
{
    PathSetResult_t result;

    const PathTarget_t target = ResolveTarget(root);
    if (!target.Ok())
    {
        result.Path          = target.Status;
        result.FailedSegment = target.FailedSegment;
        return result;
    }

    result.Set = target.Owner->Set(target.Member, value);
    if (result.Set == Status_e::Unknown)
    {
        result.Path          = PathStatus_e::UnknownMember;
        result.FailedSegment = _Segments.size() - 1;
    }
    return result;
}

PathSetResult_t Path_t::Set(ViewModel_t &root, const Value_t &value) const
{
    return Set(Value_t::FromViewModel(&root), value);
}

std::string Path_t::DescribeFailure(PathStatus_e status, size_t failedSegment) const
{
    std::string message = _Text.empty() ? std::string("(empty path)") : _Text;
    message += ": ";

    switch (status)
    {
        case PathStatus_e::Ok: return message + "ok";
        case PathStatus_e::UnknownMember: message += "unknown member"; break;
        case PathStatus_e::IndexOutOfRange: message += "index out of range"; break;
        case PathStatus_e::NotAnObject: message += "not an object (a scalar, an image or a command has no members nor elements)"; break;
        case PathStatus_e::NullValue: message += "null value"; break;
        case PathStatus_e::NotAMember: message += "does not designate a writable member of a ViewModel"; break;
        case PathStatus_e::Failed: message += "the code of the host threw"; break;
    }

    if (failedSegment < _Segments.size())
    {
        const Segment_t &segment = _Segments[failedSegment];
        message += segment.Kind == PathSegmentKind_e::Member ? " at \"" + std::string(SegmentName(failedSegment)) + "\"" : " at \"[" + std::to_string(segment.Index) + "]\"";
    }
    return message;
}

} // namespace OverlayUi
