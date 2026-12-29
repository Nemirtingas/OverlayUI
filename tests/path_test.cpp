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

#include <OverlayUi/Collection.h>
#include <OverlayUi/Log.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/Value.h>
#include <OverlayUi/ViewModel.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace OverlayUi;
using namespace std::string_literals;

// ----- Allocation counter ----------------------------------------------------------------------------------------------------------
// Replaces the global operator new of this executable only. It counts the allocations of the calling thread while it is armed, to check that the
// resolution of a path allocates nothing.

namespace
{

thread_local bool t_CountAllocations = false;
thread_local size_t t_Allocations    = 0;

void *Allocate(size_t size)
{
    if (t_CountAllocations)
        ++t_Allocations;

    if (void *memory = std::malloc(size == 0 ? 1 : size))
        return memory;
    throw std::bad_alloc();
}

// Runs `function` and returns how many times this thread allocated meanwhile.
template <typename F>
size_t CountAllocations(F &&function)
{
    t_Allocations      = 0;
    t_CountAllocations = true;
    function();
    t_CountAllocations = false;
    return t_Allocations;
}

} // namespace

void *operator new(size_t size)
{
    return Allocate(size);
}

void *operator new[](size_t size)
{
    return Allocate(size);
}

void operator delete(void *memory) noexcept
{
    std::free(memory);
}

void operator delete[](void *memory) noexcept
{
    std::free(memory);
}

void operator delete(void *memory, size_t) noexcept
{
    std::free(memory);
}

void operator delete[](void *memory, size_t) noexcept
{
    std::free(memory);
}

namespace
{

int g_Failures = 0;

#define CHECK(condition)                                                                          \
    do                                                                                            \
    {                                                                                             \
        if (!(condition))                                                                         \
        {                                                                                         \
            std::fprintf(stderr, "  CHECK failed: %s (%s:%d)\n", #condition, __FILE__, __LINE__); \
            ++g_Failures;                                                                         \
        }                                                                                         \
    } while (0)

void RecordError(const char *message, void *userData)
{
    static_cast<std::vector<std::string> *>(userData)->push_back(message);
}

// Resolution only runs in the UI queue: the fixture holds a frame, and records the errors reported through the queue.
struct Fixture_t
{
    Fixture_t()
    {
        Queue.SetErrorCallback(&RecordError, &Errors);
        Frame = Queue.EnterFrame();
    }

    std::vector<std::string> Errors; // Declared before the queue: it must outlive the callback.
    UiQueue_t Queue;
    FrameScope_t Frame;
};

// ----- The model of the tests: three levels, lists, a list of lists ------------------------------------------------------------------------

struct Profile_t : ViewModel_t
{
    Profile_t()
    {
        Property("Name", &Name);
        Property("Level", &Level);
        Property("Online", &Online);
    }

    std::string Name = "Bob";
    int Level        = 3;
    bool Online      = true;
};

struct Settings_t : ViewModel_t
{
    Settings_t()
    {
        Property("Volume", &Volume);
        Property("Double", [this]() { return Volume * 2; });
        Child("Profile", &Profile);
    }

    int Volume = 5;
    Profile_t Profile;
};

struct Entry_t
{
    int Id = 0;
    std::string Title;
    int Score = 0;
};

struct EntryViewModel_t : ViewModel_t
{
    explicit EntryViewModel_t(Entry_t &entry)
    {
        Property("Title", &entry.Title);
        Property("Score", &entry.Score);
    }
};

struct Group_t
{
    int Id = 0;
    std::string Name;
    std::vector<std::string> Tags;
};

struct GroupViewModel_t : ViewModel_t
{
    explicit GroupViewModel_t(Group_t &group)
    {
        Property("Name", &group.Name);
        List("Tags", &group.Tags);
    }
};

Entry_t MakeEntry(int id, std::string title, int score = 0)
{
    Entry_t entry;
    entry.Id    = id;
    entry.Title = std::move(title);
    entry.Score = score;
    return entry;
}

struct Root_t : ViewModel_t
{
    Root_t()
    {
        Property("Name", &Name);
        Property("Number", &Number);
        Property("Flag", &Flag);
        Property("Locked", []() { return 1; });
        Property("BadGetter", []() -> int { throw std::runtime_error("getter failed"); });
        Property("BadSetter", []() { return 1; }, [](int) { throw std::runtime_error("setter failed"); });
        Command("Do", []() {});

        Child("Settings", &Settings);
        Child("Selected", [this]() { return Selected; });

        List("Inventory", &Inventory, [](Entry_t &entry) { return std::make_unique<EntryViewModel_t>(entry); }, [](const Entry_t &entry) { return entry.Id; });
        List("Lines", &Lines);
        List("Groups", &Groups, [](Group_t &group) { return std::make_unique<GroupViewModel_t>(group); }, [](const Group_t &group) { return group.Id; });

        Inventory = {MakeEntry(10, "sword", 7), MakeEntry(20, "shield", 8), MakeEntry(30, "potion", 9)};
        Lines     = {"alpha", "beta"};

        Group_t first;
        first.Id   = 1;
        first.Name = "tools";
        first.Tags = {"a", "b", "c"};
        Group_t second;
        second.Id   = 2;
        second.Name = "weapons";
        second.Tags = {"x"};
        Groups.push_back(first);
        Groups.push_back(second);
    }

    std::string Name = "Root";
    int Number       = 42;
    bool Flag        = false;
    Settings_t Settings;
    Settings_t *Selected = nullptr;
    std::vector<Entry_t> Inventory;
    std::vector<std::string> Lines;
    std::vector<Group_t> Groups;
};

Path_t Parse(std::string_view text)
{
    PathParseResult_t result = Path_t::Parse(text);
    CHECK(result.Ok);
    return std::move(result.Path);
}

// ----- Parsing ---------------------------------------------------------------------------------------------------------------------

void ParseValidPaths()
{
    {
        const PathParseResult_t result = Path_t::Parse("A.B");
        CHECK(result.Ok && result.Error.empty());
        CHECK(result.Path.SegmentCount() == 2 && !result.Path.IsEmpty() && result.Path.Text() == "A.B");
        CHECK(result.Path.SegmentKind(0) == PathSegmentKind_e::Member && result.Path.SegmentName(0) == "A");
        CHECK(result.Path.SegmentKind(1) == PathSegmentKind_e::Member && result.Path.SegmentName(1) == "B");
    }
    {
        const Path_t path = Parse("Liste[3].Titre");
        CHECK(path.SegmentCount() == 3);
        CHECK(path.SegmentKind(0) == PathSegmentKind_e::Member && path.SegmentName(0) == "Liste");
        CHECK(path.SegmentKind(1) == PathSegmentKind_e::Index && path.SegmentIndex(1) == 3 && path.SegmentName(1).empty());
        CHECK(path.SegmentKind(2) == PathSegmentKind_e::Member && path.SegmentName(2) == "Titre");
    }
    {
        const Path_t path = Parse("Groups[12][0].Name_2");
        CHECK(path.SegmentCount() == 4);
        CHECK(path.SegmentIndex(1) == 12 && path.SegmentIndex(2) == 0 && path.SegmentName(3) == "Name_2");
    }
    {
        // A path can start with an index (the root is a list), and an index can have leading zeros.
        const Path_t path = Parse("[1][007]");
        CHECK(path.SegmentCount() == 2 && path.SegmentIndex(0) == 1 && path.SegmentIndex(1) == 7);
    }
    {
        // Names follow the rule of the members: UTF-8 bytes are letters, '_' starts a name.
        const Path_t path = Parse("_x.Été");
        CHECK(path.SegmentCount() == 2 && path.SegmentName(0) == "_x" && path.SegmentName(1) == "Été");
    }

    // The empty path and "." designate the root.
    CHECK(Path_t().IsEmpty() && Path_t().Text().empty());
    CHECK(Path_t::Parse("").Ok && Path_t::Parse("").Path.IsEmpty());
    CHECK(Path_t::Parse(".").Ok && Path_t::Parse(".").Path.IsEmpty() && Path_t::Parse(".").Path.Text() == ".");
    CHECK(Parse("") == Parse("."));

    // Equality compares the segments.
    CHECK(
        Parse("A.B[2]") == Parse("A.B[2]") && Parse("A.B[2]") != Parse("A.B[3]") && Parse("A.B") != Parse("A.C") && Parse("A") != Parse("A.B") && Parse("[1]") != Parse("A") &&
        Parse("A[01]") == Parse("A[1]"));

    // A copy is independent of the original.
    Path_t copy;
    {
        const Path_t original = Parse("Settings.Volume");
        copy                  = original;
    }
    CHECK(copy.SegmentCount() == 2 && copy.SegmentName(1) == "Volume");
}

void ParseErrorsHavePositions()
{
    struct Case_t
    {
        const char *Text;
        size_t Position;
        const char *ErrorContains;
    };

    const Case_t cases[] = {
        {" A", 0, "expected a member name or '['"},
        {"A B", 1, "unexpected ' '"},
        {"A ", 1, "unexpected ' '"},
        {"1A", 0, "expected a member name or '['"},
        {"-A", 0, "expected a member name or '['"},
        {".A", 0, "expected a member name or '['"},
        {"A..B", 2, "expected a member name after '.'"},
        {"A.", 2, "expected a member name after '.'"},
        {"A.1", 2, "expected a member name after '.'"},
        {"A.[1]", 2, "expected a member name after '.'"},
        {"A[", 2, "expected a digit"},
        {"A[]", 2, "expected a digit after '[', found ']'"},
        {"A[x]", 2, "expected a digit after '[', found 'x'"},
        {"A[-1]", 2, "expected a digit"},
        {"A[1", 3, "expected ']'"},
        {"A[1x]", 3, "expected ']', found 'x'"},
        {"A[1 ]", 3, "expected ']', found ' '"},
        {"A[1]B", 4, "unexpected 'B'"},
        {"A]", 1, "unexpected ']'"},
        {"A[1]]", 4, "unexpected ']'"},
        {"A.B C", 3, "unexpected ' '"},
        {"A[99999999999999999999999]", 2, "too large"},
        {"[", 1, "expected a digit"},
        {"]", 0, "expected a member name or '['"},
        {"A-B", 1, "unexpected '-'"},
        {"A\tB", 1, "unexpected a non printable character"},
    };

    for (const Case_t &test : cases)
    {
        const PathParseResult_t result = Path_t::Parse(test.Text);
        const bool messageOk           = result.Error.find(test.ErrorContains) != std::string::npos;
        if (result.Ok || result.Position != test.Position || !messageOk || !result.Path.IsEmpty())
            std::fprintf(stderr, "  parse \"%s\": ok=%d position=%zu error=\"%s\"\n", test.Text, result.Ok ? 1 : 0, result.Position, result.Error.c_str());
        CHECK(!result.Ok);
        CHECK(result.Position == test.Position);
        CHECK(messageOk);
        CHECK(result.Path.IsEmpty());
    }

    // The largest index that fits is accepted.
    CHECK(Path_t::Parse("A[18446744073709551615]").Ok || sizeof(size_t) < 8);
}

// ----- Resolution ------------------------------------------------------------------------------------------------------------------

void ResolveThreeLevels()
{
    Fixture_t fixture;
    Root_t root;

    // A member of the root.
    PathResult_t result = Parse("Name").Resolve(root);
    CHECK(result.Ok() && result.Value == Value_t("Root"));

    // Two and three levels.
    result = Parse("Settings.Volume").Resolve(root);
    CHECK(result.Ok() && result.Value == Value_t(5));
    result = Parse("Settings.Double").Resolve(root);
    CHECK(result.Ok() && result.Value == Value_t(10));
    result = Parse("Settings.Profile.Name").Resolve(root);
    CHECK(result.Ok() && result.Value == Value_t("Bob"));
    result = Parse("Settings.Profile.Level").Resolve(root);
    CHECK(result.Ok() && result.Value == Value_t(3));
    result = Parse("Settings.Profile.Online").Resolve(root);
    CHECK(result.Ok() && result.Value == Value_t(true));

    // The live objects are read: a change shows at the next resolution.
    root.Settings.Profile.Name = "Alice";
    root.Settings.Volume       = 8;
    CHECK(Parse("Settings.Profile.Name").Resolve(root).Value == Value_t("Alice"));
    CHECK(Parse("Settings.Double").Resolve(root).Value == Value_t(16));

    // The value reached can be an object: a ViewModel, a list, a command.
    result = Parse("Settings.Profile").Resolve(root);
    CHECK(result.Ok() && result.Value.AsViewModel() == &root.Settings.Profile);
    result = Parse("Inventory").Resolve(root);
    CHECK(result.Ok() && result.Value.Type() == ValueType_e::List && result.Value.AsList()->Count() == 3);
    result = Parse("Do").Resolve(root);
    CHECK(result.Ok() && result.Value.AsCommand() != nullptr && result.Value.AsCommand()->Name() == "Do");

    // The empty path is the root; the root can be given as a Value_t.
    result = Parse("").Resolve(root);
    CHECK(result.Ok() && result.Value.AsViewModel() == &root);
    result = Parse(".").Resolve(Value_t::FromViewModel(&root));
    CHECK(result.Ok() && result.Value.AsViewModel() == &root);
    result = Parse("Name").Resolve(Value_t::FromViewModel(&root));
    CHECK(result.Ok() && result.Value == Value_t("Root"));

    // A scalar root with the empty path is itself.
    result = Parse("").Resolve(Value_t(12));
    CHECK(result.Ok() && result.Value == Value_t(12));

    CHECK(fixture.Errors.empty());
}

void ResolveListsAndCounts()
{
    Fixture_t fixture;
    Root_t root;

    CHECK(Parse("Inventory.Count").Resolve(root).Value == Value_t(3));
    CHECK(Parse("Inventory[0].Title").Resolve(root).Value == Value_t("sword"));
    CHECK(Parse("Inventory[2].Title").Resolve(root).Value == Value_t("potion"));
    CHECK(Parse("Inventory[1].Score").Resolve(root).Value == Value_t(8));
    CHECK(Parse("Inventory[1]").Resolve(root).Value.Type() == ValueType_e::ViewModel);

    // A list of scalars.
    CHECK(Parse("Lines[1]").Resolve(root).Value == Value_t("beta"));
    CHECK(Parse("Lines.Count").Resolve(root).Value == Value_t(2));

    // A list inside the element of a list.
    CHECK(Parse("Groups.Count").Resolve(root).Value == Value_t(2));
    CHECK(Parse("Groups[0].Name").Resolve(root).Value == Value_t("tools"));
    CHECK(Parse("Groups[0].Tags.Count").Resolve(root).Value == Value_t(3));
    CHECK(Parse("Groups[0].Tags[2]").Resolve(root).Value == Value_t("c"));
    CHECK(Parse("Groups[1].Tags[0]").Resolve(root).Value == Value_t("x"));

    // A path that starts with an index: the root is a list.
    const Value_t inventory = Parse("Inventory").Resolve(root).Value;
    CHECK(Parse("[1].Title").Resolve(inventory).Value == Value_t("shield"));
    CHECK(Parse("Count").Resolve(inventory).Value == Value_t(3));
    CHECK(Parse("[5]").Resolve(inventory).Status == PathStatus_e::IndexOutOfRange);

    // A list of lists implemented by the host: `[1][2]`.
    struct Row_t final : IList_t
    {
        size_t Count() const override { return Values.size(); }
        Value_t At(size_t index) const override { return index < Values.size() ? Value_t(Values[index]) : Value_t(); }
        Value_t KeyAt(size_t index) const override { return Value_t(index); }
        std::vector<int> Values;
    };
    struct Matrix_t final : IList_t
    {
        size_t Count() const override { return Rows.size(); }
        Value_t At(size_t index) const override { return index < Rows.size() ? Value_t::FromList(&Rows[index]) : Value_t(); }
        Value_t KeyAt(size_t index) const override { return Value_t(index); }
        std::vector<Row_t> Rows;
    };
    Matrix_t matrix;
    matrix.Rows.resize(2);
    matrix.Rows[0].Values = {1, 2};
    matrix.Rows[1].Values = {3, 4, 5};
    CHECK(Parse("[1][2]").Resolve(Value_t::FromList(&matrix)).Value == Value_t(5));
    CHECK(Parse("[0].Count").Resolve(Value_t::FromList(&matrix)).Value == Value_t(2));
    CHECK(Parse("[0][2]").Resolve(Value_t::FromList(&matrix)).Status == PathStatus_e::IndexOutOfRange);

    CHECK(fixture.Errors.empty());
}

void ResolveFollowsAListModifiedBetweenResolutions()
{
    Fixture_t fixture;
    Root_t root;

    const Path_t third  = Parse("Inventory[3].Title");
    const Path_t first  = Parse("Inventory[0].Title");
    const Path_t count  = Parse("Inventory.Count");
    const Path_t second = Parse("Inventory[1].Title");

    CHECK(third.Resolve(root).Status == PathStatus_e::IndexOutOfRange && count.Resolve(root).Value == Value_t(3));

    // Append: the same path now resolves.
    root.Inventory.push_back(MakeEntry(40, "bow"));
    CHECK(count.Resolve(root).Value == Value_t(4));
    CHECK(third.Resolve(root).Ok() && third.Resolve(root).Value == Value_t("bow"));

    // Insert at the front: the positions shift, the paths read the element that is now there.
    CHECK(first.Resolve(root).Value == Value_t("sword"));
    root.Inventory.insert(root.Inventory.begin(), MakeEntry(5, "dagger"));
    CHECK(count.Resolve(root).Value == Value_t(5));
    CHECK(first.Resolve(root).Value == Value_t("dagger"));
    CHECK(second.Resolve(root).Value == Value_t("sword"));

    // Erase: the list shrinks and a path beyond the end fails with a typed error again.
    root.Inventory.erase(root.Inventory.begin(), root.Inventory.begin() + 3);
    CHECK(count.Resolve(root).Value == Value_t(2));
    CHECK(first.Resolve(root).Value == Value_t("potion"));
    PathResult_t beyond = Parse("Inventory[2].Title").Resolve(root);
    CHECK(beyond.Status == PathStatus_e::IndexOutOfRange && beyond.FailedSegment == 1);

    // Cleared: everything is out of range, `Count` is zero.
    root.Inventory.clear();
    CHECK(count.Resolve(root).Value == Value_t(0));
    CHECK(first.Resolve(root).Status == PathStatus_e::IndexOutOfRange);

    CHECK(fixture.Errors.empty());
}

void ResolveStableKeysAfterInsertionAndRemoval()
{
    Fixture_t fixture;
    Root_t root;

    const IList_t *inventory = Parse("Inventory").Resolve(root).Value.AsList();

    // vector: the key of an element is its id, whatever its position.
    CHECK(inventory->KeyAt(0) == Value_t(10) && inventory->KeyAt(1) == Value_t(20) && inventory->KeyAt(2) == Value_t(30));
    root.Inventory.insert(root.Inventory.begin() + 1, MakeEntry(15, "axe"));
    CHECK(inventory->Count() == 4);
    CHECK(inventory->KeyAt(0) == Value_t(10) && inventory->KeyAt(1) == Value_t(15) && inventory->KeyAt(2) == Value_t(20) && inventory->KeyAt(3) == Value_t(30));
    CHECK(Parse("Inventory[2].Title").Resolve(root).Value == Value_t("shield"));
    root.Inventory.erase(root.Inventory.begin());
    CHECK(inventory->Count() == 3 && inventory->KeyAt(0) == Value_t(15) && inventory->KeyAt(2) == Value_t(30));
    CHECK(Parse("Inventory[2].Title").Resolve(root).Value == Value_t("potion"));

    // map with string keys.
    struct Holder_t : ViewModel_t
    {
        Holder_t()
        {
            List("Players", &Players, [](const std::string &, Entry_t &entry) { return std::make_unique<EntryViewModel_t>(entry); });
            Players["bob"]   = MakeEntry(0, "Bob");
            Players["carol"] = MakeEntry(0, "Carol");
        }

        std::map<std::string, Entry_t> Players;
    };

    Holder_t holder;
    const IList_t *players = Parse("Players").Resolve(holder).Value.AsList();
    CHECK(players->KeyAt(0) == Value_t("bob") && players->KeyAt(1) == Value_t("carol"));
    CHECK(Parse("Players[1].Title").Resolve(holder).Value == Value_t("Carol"));

    holder.Players["alice"] = MakeEntry(0, "Alice");
    CHECK(Parse("Players.Count").Resolve(holder).Value == Value_t(3));
    CHECK(players->KeyAt(0) == Value_t("alice") && players->KeyAt(1) == Value_t("bob") && players->KeyAt(2) == Value_t("carol"));
    CHECK(Parse("Players[2].Title").Resolve(holder).Value == Value_t("Carol"));
    holder.Players.erase("bob");
    CHECK(players->Count() == 2 && players->KeyAt(0) == Value_t("alice") && players->KeyAt(1) == Value_t("carol"));
    CHECK(Parse("Players[1].Title").Resolve(holder).Value == Value_t("Carol"));
    CHECK(Parse("Players[2].Title").Resolve(holder).Status == PathStatus_e::IndexOutOfRange);

    CHECK(fixture.Errors.empty());
}

// ----- Resolution errors -----------------------------------------------------------------------------------------------------------

void ResolveErrorsAreTyped()
{
    Fixture_t fixture;
    Root_t root;

    struct Case_t
    {
        const char *Text;
        PathStatus_e Status;
        size_t FailedSegment;
    };

    const Case_t cases[] = {
        // Unknown segment.
        {"Missing", PathStatus_e::UnknownMember, 0},
        {"Settings.Missing", PathStatus_e::UnknownMember, 1},
        {"Settings.Profile.Missing", PathStatus_e::UnknownMember, 2},
        {"Missing.Name", PathStatus_e::UnknownMember, 0},
        {"Inventory.Size", PathStatus_e::UnknownMember, 1},  // A list has `Count` only.
        {"Inventory.count", PathStatus_e::UnknownMember, 1}, // Case sensitive.
        {"Inventory[0].Missing", PathStatus_e::UnknownMember, 2},
        // Index out of range.
        {"Inventory[3]", PathStatus_e::IndexOutOfRange, 1},
        {"Inventory[3].Title", PathStatus_e::IndexOutOfRange, 1},
        {"Inventory[99999].Title", PathStatus_e::IndexOutOfRange, 1},
        {"Lines[2]", PathStatus_e::IndexOutOfRange, 1},
        {"Groups[0].Tags[3]", PathStatus_e::IndexOutOfRange, 3},
        // Traversal of a value that is not an object.
        {"Name.Length", PathStatus_e::NotAnObject, 1},
        {"Number.X", PathStatus_e::NotAnObject, 1},
        {"Flag[0]", PathStatus_e::NotAnObject, 1},
        {"Name[0]", PathStatus_e::NotAnObject, 1},
        {"Do.Name", PathStatus_e::NotAnObject, 1},
        {"Settings[0]", PathStatus_e::NotAnObject, 1}, // A ViewModel has no elements.
        {"Settings.Profile[1]", PathStatus_e::NotAnObject, 2},
        {"Lines[0].Length", PathStatus_e::NotAnObject, 2},
        {"Lines[0][0]", PathStatus_e::NotAnObject, 2},
        {"Inventory[0].Title.X", PathStatus_e::NotAnObject, 3},
        // A null value (nothing selected) in the middle of the path.
        {"Selected.Volume", PathStatus_e::NullValue, 1},
        {"Selected[0]", PathStatus_e::NullValue, 1},
        {"Selected.Profile.Name", PathStatus_e::NullValue, 1},
        // The code of the host threw.
        {"BadGetter", PathStatus_e::Failed, 0},
    };

    for (const Case_t &test : cases)
    {
        const PathResult_t result = Parse(test.Text).Resolve(root);
        if (result.Status != test.Status || result.FailedSegment != test.FailedSegment)
            std::fprintf(stderr, "  resolve \"%s\": %s at segment %zu\n", test.Text, ToString(result.Status), result.FailedSegment);
        CHECK(result.Status == test.Status);
        CHECK(result.FailedSegment == test.FailedSegment);
        CHECK(!result.Ok() && result.Value.IsNull());
    }

    // Only the host's exception was reported, once; the others are values.
    CHECK(fixture.Errors.size() == 1 && fixture.Errors[0] == "getter \"BadGetter\": getter failed");

    // A root that is not an object.
    CHECK(Parse("A").Resolve(Value_t(1)).Status == PathStatus_e::NotAnObject);
    CHECK(Parse("[0]").Resolve(Value_t("text")).Status == PathStatus_e::NotAnObject);
    CHECK(Parse("A").Resolve(Value_t()).Status == PathStatus_e::NullValue);
    CHECK(Parse("[0]").Resolve(Value_t()).Status == PathStatus_e::NullValue);

    // A null child that becomes non-null.
    root.Selected = &root.Settings;
    CHECK(Parse("Selected.Volume").Resolve(root).Value == Value_t(5));
}

void ResolveFailsWhenAListThrows()
{
    Fixture_t fixture;

    struct Bad_t final : IList_t
    {
        size_t Count() const override { return 3; }
        Value_t At(size_t) const override { throw std::runtime_error("at failed"); }
        Value_t KeyAt(size_t) const override { return Value_t(); }
    };

    Bad_t bad;
    ViewModel_t vm;
    CHECK(vm.List("Bad", &bad));

    const PathResult_t result = Parse("Bad[1]").Resolve(vm);
    CHECK(result.Status == PathStatus_e::Failed && result.FailedSegment == 1);
    CHECK(fixture.Errors.size() == 1 && fixture.Errors[0] == "at failed");
    CHECK(Parse("Bad.Count").Resolve(vm).Value == Value_t(3));
}

// A path is resolved on every frame by a binding: the exception of a list of the host is reported once, and again after a resolution that did not
// meet it.
void AThrowingListIsReportedOncePerFailure()
{
    Fixture_t fixture;

    struct Flaky_t final : IList_t
    {
        size_t Count() const override { return Size; }
        Value_t At(size_t) const override
        {
            if (Fail)
                throw std::runtime_error("at failed");
            return Value_t("fine");
        }
        Value_t KeyAt(size_t index) const override { return Value_t(static_cast<int64_t>(index)); }
        bool Fail   = true;
        size_t Size = 3;
    };

    Flaky_t list;
    ViewModel_t vm;
    CHECK(vm.List("Host", &list));
    CHECK(vm.List("Other", &list));

    const Path_t path = Parse("Host[1]");
    for (int frame = 0; frame < 100; ++frame)
        CHECK(path.Resolve(vm).Status == PathStatus_e::Failed);
    CHECK(fixture.Errors.size() == 1 && fixture.Errors[0] == "at failed");

    // A copy keeps what was reported; another Path_t has its own state.
    const Path_t copy = path;
    CHECK(copy.Resolve(vm).Status == PathStatus_e::Failed);
    CHECK(fixture.Errors.size() == 1);
    const Path_t other = Parse("Other[2]");
    CHECK(other.Resolve(vm).Status == PathStatus_e::Failed);
    CHECK(other.Resolve(vm).Status == PathStatus_e::Failed);
    CHECK(fixture.Errors.size() == 2);

    // The part of the path that works, then the list works again: reported again when it fails again, once.
    list.Fail = false;
    CHECK(path.Resolve(vm).Value == Value_t("fine"));
    list.Fail = true;
    for (int frame = 0; frame < 100; ++frame)
        CHECK(path.Resolve(vm).Status == PathStatus_e::Failed);
    CHECK(fixture.Errors.size() == 3);

    // A resolution that fails for another reason does not hide the exception for ever: it counts as a recovery.
    list.Size = 1;
    CHECK(path.Resolve(vm).Status == PathStatus_e::IndexOutOfRange);
    list.Size = 3;
    CHECK(path.Resolve(vm).Status == PathStatus_e::Failed);
    CHECK(path.Resolve(vm).Status == PathStatus_e::Failed);
    CHECK(fixture.Errors.size() == 4);
}

void DescribeFailureNamesThePath()
{
    Fixture_t fixture;
    Root_t root;

    const Path_t path     = Parse("Inventory[3].Title");
    const PathResult_t r1 = path.Resolve(root);
    CHECK(path.DescribeFailure(r1.Status, r1.FailedSegment) == "Inventory[3].Title: index out of range at \"[3]\"");

    const Path_t missing  = Parse("Settings.Missing");
    const PathResult_t r2 = missing.Resolve(root);
    CHECK(missing.DescribeFailure(r2.Status, r2.FailedSegment) == "Settings.Missing: unknown member at \"Missing\"");

    const Path_t nothing  = Parse("Selected.Volume");
    const PathResult_t r3 = nothing.Resolve(root);
    CHECK(nothing.DescribeFailure(r3.Status, r3.FailedSegment) == "Selected.Volume: null value at \"Volume\"");

    CHECK(Path_t().DescribeFailure(PathStatus_e::NotAMember, 0).find("(empty path)") == 0);
    CHECK(std::string(ToString(PathStatus_e::IndexOutOfRange)) == "IndexOutOfRange");
    CHECK(std::string(ToString(PathStatus_e::NullValue)) == "NullValue");
}

// ----- Writing ---------------------------------------------------------------------------------------------------------------------

void SetThroughAPath()
{
    Fixture_t fixture;
    Root_t root;

    PathSetResult_t set = Parse("Settings.Volume").Set(root, 11);
    CHECK(set.Ok() && root.Settings.Volume == 11);

    set = Parse("Settings.Profile.Name").Set(root, "Carol");
    CHECK(set.Ok() && root.Settings.Profile.Name == "Carol");

    set = Parse("Inventory[1].Title").Set(root, "buckler");
    CHECK(set.Ok() && root.Inventory[1].Title == "buckler");

    set = Parse("Groups[0].Name").Set(root, "gear");
    CHECK(set.Ok() && root.Groups[0].Name == "gear");

    // A conversion is done as for ViewModel_t::Set.
    set = Parse("Number").Set(root, "17");
    CHECK(set.Ok() && root.Number == 17);

    // The errors of the member.
    set = Parse("Locked").Set(root, 2);
    CHECK(!set.Ok() && set.Path == PathStatus_e::Ok && set.Set == Status_e::ReadOnly);
    set = Parse("Settings.Double").Set(root, 2);
    CHECK(!set.Ok() && set.Path == PathStatus_e::Ok && set.Set == Status_e::ReadOnly);
    set = Parse("Settings").Set(root, 2); // A ViewModel property is read-only.
    CHECK(set.Set == Status_e::ReadOnly);
    set = Parse("Number").Set(root, "text");
    CHECK(!set.Ok() && set.Set == Status_e::TypeMismatch && root.Number == 17);
    set = Parse("BadSetter").Set(root, 1);
    CHECK(!set.Ok() && set.Set == Status_e::Failed);
    CHECK(fixture.Errors.size() == 1 && fixture.Errors[0] == "setter failed");

    // A member that does not exist is a path error.
    set = Parse("Settings.Missing").Set(root, 1);
    CHECK(!set.Ok() && set.Path == PathStatus_e::UnknownMember && set.FailedSegment == 1);
    set = Parse("Missing").Set(root, 1);
    CHECK(set.Path == PathStatus_e::UnknownMember && set.FailedSegment == 0);

    // A path that cannot be walked.
    set = Parse("Inventory[9].Title").Set(root, "x");
    CHECK(set.Path == PathStatus_e::IndexOutOfRange && set.FailedSegment == 1);
    set = Parse("Selected.Volume").Set(root, 1);
    CHECK(set.Path == PathStatus_e::NullValue && set.FailedSegment == 1);
    set = Parse("Name.Length").Set(root, 1);
    CHECK(set.Path == PathStatus_e::NotAnObject && set.FailedSegment == 1);

    // A path that does not end with a member of a ViewModel cannot be written.
    set = Parse("").Set(root, 1);
    CHECK(set.Path == PathStatus_e::NotAMember);
    set = Parse("Inventory[0]").Set(root, 1);
    CHECK(set.Path == PathStatus_e::NotAMember && set.FailedSegment == 1);
    set = Parse("Inventory.Count").Set(root, 1);
    CHECK(set.Path == PathStatus_e::NotAMember && set.FailedSegment == 1);
    set = Parse("Lines[0]").Set(root, "x");
    CHECK(set.Path == PathStatus_e::NotAMember);
}

void ResolveTargetGivesTheOwnerAndTheMember()
{
    Fixture_t fixture;
    Root_t root;

    const Path_t path   = Parse("Settings.Profile.Level");
    PathTarget_t target = path.ResolveTarget(root);
    CHECK(target.Ok() && target.Owner == &root.Settings.Profile && target.Member == "Level");
    CHECK(target.Owner->Set(target.Member, 9) == Status_e::Ok && root.Settings.Profile.Level == 9);

    // Member points into the Path_t: keep the path alive while using it.
    const Path_t name = Parse("Name");
    target            = name.ResolveTarget(root);
    CHECK(target.Ok() && target.Owner == &root && target.Member == "Name");

    // The member is not looked up.
    const Path_t nope = Parse("Settings.Nope");
    target            = nope.ResolveTarget(root);
    CHECK(target.Ok() && target.Member == "Nope");
    CHECK(target.Owner->Get(target.Member).Status == Status_e::Unknown);

    const Path_t score = Parse("Inventory[2].Score");
    target             = score.ResolveTarget(root);
    CHECK(target.Ok() && target.Owner == Parse("Inventory[2]").Resolve(root).Value.AsViewModel() && target.Member == "Score");

    target = Parse("Selected.Volume").ResolveTarget(root);
    CHECK(target.Status == PathStatus_e::NullValue && target.Owner == nullptr);
    target = Parse("Inventory[7].Score").ResolveTarget(root);
    CHECK(target.Status == PathStatus_e::IndexOutOfRange && target.FailedSegment == 1);
    target = Parse("Number.Value").ResolveTarget(root);
    CHECK(target.Status == PathStatus_e::NotAnObject);
    target = Parse("Inventory.Count").ResolveTarget(root);
    CHECK(target.Status == PathStatus_e::NotAMember);
}

// ----- No allocation ---------------------------------------------------------------------------------------------------------------

void ResolutionDoesNotAllocate()
{
    Fixture_t fixture;
    Root_t root;

    // The counter works.
    CHECK(
        CountAllocations(
            []
            {
                std::string text(200, 'x');
                (void)text;
            }) >= 1);

    const Path_t paths[] = {
        Parse("Number"),
        Parse("Flag"),
        Parse("Name"),
        Parse("Settings.Volume"),
        Parse("Settings.Profile.Level"),
        Parse("Settings.Profile.Name"), // "Bob" fits in the small string buffer: the copy of the result does not allocate.
        Parse("Settings.Profile"),
        Parse("Do"),
        Parse("Inventory"),
        Parse("Inventory.Count"),
        Parse("Inventory[1].Score"),
        Parse("Inventory[2].Title"), // "potion"
        Parse("Inventory[2]"),
        Parse("Lines[1]"), // "beta"
        Parse("Groups[0].Tags.Count"),
        Parse("Groups[1].Tags[0]"),
        Parse("Groups[0].Name"),
        Parse(""),
    };

    // The first read of an element creates its ViewModel (the list allocates it, once). Read everything once, then count.
    for (const Path_t &path : paths)
        CHECK(path.Resolve(root).Ok());

    const Value_t viewModelRoot = Value_t::FromViewModel(&root);
    for (int round = 0; round < 3; ++round)
    {
        for (const Path_t &path : paths)
        {
            PathResult_t result;
            const size_t allocations = CountAllocations([&] { result = path.Resolve(viewModelRoot); });
            if (allocations != 0)
                std::fprintf(stderr, "  \"%s\" allocated %zu time(s)\n", path.Text().c_str(), allocations);
            CHECK(allocations == 0);
            CHECK(result.Ok());
        }
    }

    // Resolve(ViewModel_t &) as well.
    {
        const Path_t path = Parse("Inventory[1].Score");
        PathResult_t result;
        CHECK(CountAllocations([&] { result = path.Resolve(root); }) == 0 && result.Value == Value_t(8));
    }

    // The list changed between two frames: after one frame that makes the new ViewModels, resolution allocates nothing again.
    root.Inventory.insert(root.Inventory.begin(), MakeEntry(5, "dagger", 1));
    CHECK(Parse("Inventory[0].Title").Resolve(root).Value == Value_t("dagger"));
    CHECK(Parse("Inventory[1].Title").Resolve(root).Value == Value_t("sword"));
    CHECK(Parse("Inventory[2].Title").Resolve(root).Value == Value_t("shield"));
    CHECK(Parse("Inventory[3].Title").Resolve(root).Value == Value_t("potion"));
    {
        const Path_t path = Parse("Inventory[3].Title");
        PathResult_t result;
        CHECK(CountAllocations([&] { result = path.Resolve(root); }) == 0 && result.Value == Value_t("potion"));
    }

    // The errors allocate nothing either (the message of DescribeFailure does, and is only built on the error path).
    const Path_t failing[] = {Parse("Missing"), Parse("Inventory[9].Title"), Parse("Name.Length"), Parse("Selected.Volume"), Parse("Inventory.Size")};
    for (const Path_t &path : failing)
    {
        PathResult_t result;
        CHECK(CountAllocations([&] { result = path.Resolve(root); }) == 0);
        CHECK(!result.Ok());
    }

    // Writing a number or a boolean allocates nothing.
    {
        const Path_t number = Parse("Settings.Profile.Level");
        const Path_t flag   = Parse("Settings.Profile.Online");
        PathSetResult_t a;
        PathSetResult_t b;
        CHECK(
            CountAllocations(
                [&]
                {
                    a = number.Set(root, 4);
                    b = flag.Set(root, false);
                }) == 0);
        CHECK(a.Ok() && b.Ok() && root.Settings.Profile.Level == 4 && !root.Settings.Profile.Online);
    }

    // A String longer than the small buffer is copied into the result: that is the one allocation of the common case.
    root.Name = std::string(100, 'n');
    {
        const Path_t path = Parse("Name");
        PathResult_t result;
        CHECK(CountAllocations([&] { result = path.Resolve(root); }) == 1 && result.Value.AsStringView().size() == 100);
    }

    CHECK(fixture.Errors.empty());
}

struct TestCase_t
{
    const char *Name;
    void (*Function)();
};

#define TEST_CASE(name) {#name, &name}

const TestCase_t g_Tests[] = {
    TEST_CASE(ParseValidPaths),
    TEST_CASE(ParseErrorsHavePositions),
    TEST_CASE(ResolveThreeLevels),
    TEST_CASE(ResolveListsAndCounts),
    TEST_CASE(ResolveFollowsAListModifiedBetweenResolutions),
    TEST_CASE(ResolveStableKeysAfterInsertionAndRemoval),
    TEST_CASE(ResolveErrorsAreTyped),
    TEST_CASE(ResolveFailsWhenAListThrows),
    TEST_CASE(AThrowingListIsReportedOncePerFailure),
    TEST_CASE(DescribeFailureNamesThePath),
    TEST_CASE(SetThroughAPath),
    TEST_CASE(ResolveTargetGivesTheOwnerAndTheMember),
    TEST_CASE(ResolutionDoesNotAllocate),
};

} // namespace

int main()
{
    for (const TestCase_t &test : g_Tests)
    {
        const int before = g_Failures;
        try
        {
            test.Function();
        }
        catch (const std::exception &e)
        {
            std::fprintf(stderr, "  unexpected exception: %s\n", e.what());
            ++g_Failures;
        }
        catch (...)
        {
            std::fprintf(stderr, "  unexpected exception\n");
            ++g_Failures;
        }

        std::printf("[%s] %s\n", g_Failures == before ? " ok " : "FAIL", test.Name);
        std::fflush(stdout);
    }

    std::printf("path_test: %d failed check(s)\n", g_Failures);
    return g_Failures == 0 ? 0 : 1;
}
