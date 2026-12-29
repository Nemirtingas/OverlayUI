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

#include <OverlayUi/Value.h>
#include <OverlayUi/ViewModel.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Paths
// -----
// A path designates a value reachable from a root (a ViewModel, usually the data context of a control): `Title`, `Settings.Volume`, `Items[3].Title`,
// `Items.Count`. It is what a binding refers to (Binding.h).
//
// Grammar (no space anywhere; a space is an error):
//
//     path     := "" | "." | element ( "." name | "[" index "]" )*     with element := name | "[" index "]"
//     name     := a member name: letters, digits, '_' (not first), UTF-8 bytes; see ViewModel.h
//     index    := decimal digits (at least one)
//
// The empty path and "." designate the root itself. A path starts with an index when the root is a list (the element of a list of lists, a template
// instance whose data context is a list). A `name` segment reads a member of a ViewModel; on a list the only member is `Count` (an Int). An `[index]`
// segment is the position in a list (0-based), for any list, whatever its key.
//
// Parse once, resolve every frame
// -------------------------------
// `Path_t::Parse` analyzes the text once and reports a malformed path with a position. `Resolve` then walks the path from a root on every frame:
//  - It allocates nothing in the common case: names are looked up as string views, ViewModels and lists are borrowed. The only allocation is the copy
//    of a String result longer than the small string buffer (a Value_t owns its string), and what the host's getters and adapters do themselves
//    (a list creates the ViewModel of an element the first time it is read, see Collection.h).
//  - Nothing is thrown: the outcome is a PathStatus_e. An exception of a list of the host (Count, At) is reported (ReportUiError) the first time, then
//    not again while the path keeps failing that way, and again after a resolution that succeeded or failed otherwise: a binding is resolved on every
//    frame. The state belongs to the Path_t object (a copy keeps it); a getter of a ViewModel does the same by itself (ViewModel_t::Get).
//  - It reads the live objects. A path is not a snapshot: resolve it again after the data changed (the UI does it every frame). The Value_t returned
//    is borrowed (ViewModel, list, command) under the rules of Value_t: valid for the task or frame that produced it.
//
// Threads
// -------
// Resolution runs in the UI queue (asserted in Debug). A Path_t is a plain value: it can be built and copied anywhere.

namespace OverlayUi
{

enum class PathSegmentKind_e
{
    Member, // `.Name`
    Index,  // `[3]`
};

// How a resolution ended. `Ok` or one error, all typed so that a binding can report them.
enum class PathStatus_e
{
    Ok,
    UnknownMember,   // A name that is not a member of the ViewModel, or not `Count` on a list.
    IndexOutOfRange, // `[i]` with `i` >= the number of elements of the list.
    NotAnObject,     // A segment applied to a value that has no members nor elements: a scalar, an image or a command.
    NullValue,       // A segment applied to a null value: a nested ViewModel or an element that is null (Child with a getter, nothing selected).
    NotAMember,      // ResolveTarget/Set only: the path does not end with a member of a ViewModel (empty path, `[i]`, `List.Count`), so it cannot be written.
    Failed,          // The code of the host threw (a getter, or the Count()/At() of a list). The exception was reported.
};

// "Ok", "UnknownMember", "IndexOutOfRange", "NotAnObject", "NullValue", "NotAMember", "Failed". Never null.
const char *ToString(PathStatus_e status) noexcept;

// The outcome of Path_t::Resolve.
struct PathResult_t
{
    PathStatus_e Status = PathStatus_e::Ok;
    Value_t Value;            // The value reached; null unless Status is Ok. Borrowed values follow the rules of Value_t.
    size_t FailedSegment = 0; // When Status is not Ok: the index of the segment that could not be applied.

    bool Ok() const { return Status == PathStatus_e::Ok; }
};

// The outcome of Path_t::ResolveTarget: the ViewModel that owns the last member of the path, and the name of that member.
struct PathTarget_t
{
    PathStatus_e Status = PathStatus_e::Ok;
    ViewModel_t *Owner  = nullptr; // Borrowed. Not null when Status is Ok.
    std::string_view Member;       // The last segment. Points into the Path_t: valid as long as it lives and is not modified.
    size_t FailedSegment = 0;

    bool Ok() const { return Status == PathStatus_e::Ok; }
};

// The outcome of Path_t::Set.
struct PathSetResult_t
{
    PathStatus_e Path    = PathStatus_e::Ok;  // The path could not be walked, or its last member does not exist (UnknownMember).
    Status_e Set         = Status_e::Unknown; // What ViewModel_t::Set answered (ReadOnly, TypeMismatch, Failed...); meaningful when Path is Ok.
    size_t FailedSegment = 0;

    bool Ok() const { return Path == PathStatus_e::Ok && Set == Status_e::Ok; }
};

struct PathParseResult_t;

class Path_t
{
  public:
    // The empty path: designates the root itself.
    Path_t() = default;

    // Analyzes `text`. On a malformed path the result says why and where (byte offset in `text`) and holds an empty path.
    static PathParseResult_t Parse(std::string_view text);

    // The text the path was parsed from ("" for a default path).
    const std::string &Text() const { return _Text; }

    // True for the empty path and for ".": the root itself.
    bool IsEmpty() const { return _Segments.empty(); }

    size_t SegmentCount() const { return _Segments.size(); }
    PathSegmentKind_e SegmentKind(size_t segment) const { return _Segments[segment].Kind; }

    // The name of a Member segment (a view into Text()); empty for an Index segment.
    std::string_view SegmentName(size_t segment) const;

    // The position of an Index segment; 0 for a Member segment.
    size_t SegmentIndex(size_t segment) const { return _Segments[segment].Index; }

    friend bool operator==(const Path_t &left, const Path_t &right);
    friend bool operator!=(const Path_t &left, const Path_t &right) { return !(left == right); }

    // ----- Resolution (UI queue) -----------------------------------------------------------------------------------------------------

    // Walks the path from `root` and returns the value reached. Nothing is thrown.
    PathResult_t Resolve(const Value_t &root) const;
    PathResult_t Resolve(ViewModel_t &root) const;

    // Walks all the segments but the last one, which must be a member of a ViewModel: gives that ViewModel and the member name, to write it
    // (ViewModel_t::Set) or to read it again. NotAMember when the last segment cannot be written, UnknownMember etc. when the walk fails.
    // It does not check that the member exists.
    PathTarget_t ResolveTarget(const Value_t &root) const;
    PathTarget_t ResolveTarget(ViewModel_t &root) const;

    // Writes `value` to the member the path designates (ResolveTarget, then ViewModel_t::Set). A member that does not exist is reported as
    // Path == UnknownMember, with the last segment as FailedSegment.
    PathSetResult_t Set(const Value_t &root, const Value_t &value) const;
    PathSetResult_t Set(ViewModel_t &root, const Value_t &value) const;

    // A message for a failure, once per binding for example: `Items[3].Title: index out of range at "[3]"`. `failedSegment` is the one of the result.
    // Allocates: call it on the error path only.
    std::string DescribeFailure(PathStatus_e status, size_t failedSegment) const;

  private:
    struct Segment_t
    {
        PathSegmentKind_e Kind = PathSegmentKind_e::Member;
        size_t Offset          = 0; // In _Text: of the name, or of the first digit of the index.
        size_t Length          = 0; // Of the name, or of the digits of the index.
        size_t Index           = 0;
    };

    PathResult_t _Walk(const Value_t &root, size_t segmentCount) const;

    std::string _Text;
    std::vector<Segment_t> _Segments;
    // The last walk met a throwing list and it was reported: not reported again until a walk does not (resolution is const, the state is not part of
    // the value: operator== ignores it).
    mutable bool _ListFailing = false;
};

// The outcome of Path_t::Parse.
struct PathParseResult_t
{
    bool Ok = false;
    Path_t Path;         // Valid when Ok; the empty path otherwise.
    std::string Error;   // What is wrong, when not Ok ("expected a member name after '.'").
    size_t Position = 0; // Byte offset in the parsed text where the error was found, when not Ok.
};

} // namespace OverlayUi
