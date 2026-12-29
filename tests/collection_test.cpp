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

#include <OverlayUi/Collection.h>
#include <OverlayUi/Log.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/Value.h>
#include <OverlayUi/ViewModel.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace OverlayUi;
using namespace std::string_literals;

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

// The lists only run in the UI queue: the fixture holds a frame, and records the errors reported through the queue.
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

struct Item_t
{
    int Id = 0;
    std::string Title;
    bool Done = false;
};

// Counts the ViewModels created and destroyed, to check when a list makes a new one.
int g_Created   = 0;
int g_Destroyed = 0;

class ItemViewModel_t : public ViewModel_t
{
  public:
    explicit ItemViewModel_t(Item_t &item)
    {
        ++g_Created;
        Property("Id", &static_cast<const Item_t &>(item).Id);
        Property("Title", &item.Title);
        Property("Done", &item.Done);
    }

    ~ItemViewModel_t() override { ++g_Destroyed; }
};

class ConstItemViewModel_t : public ViewModel_t
{
  public:
    explicit ConstItemViewModel_t(const Item_t &item)
    {
        ++g_Created;
        Property("Title", &item.Title);
    }

    ~ConstItemViewModel_t() override { ++g_Destroyed; }
};

void ResetCounters()
{
    g_Created   = 0;
    g_Destroyed = 0;
}

// The lists of the tests, declared the way a developer does it.
class Catalog_t : public ViewModel_t
{
  public:
    Catalog_t()
    {
        List("Items", &Items, [](Item_t &item) { return std::make_unique<ItemViewModel_t>(item); }, [](const Item_t &item) { return item.Id; });
    }

    std::vector<Item_t> Items;
};

Item_t MakeItem(int id, std::string title)
{
    Item_t item;
    item.Id    = id;
    item.Title = std::move(title);
    return item;
}

std::string TitleAt(const IList_t &list, size_t index)
{
    ViewModel_t *viewModel = list.At(index).AsViewModel();
    return viewModel == nullptr ? "<none>" : viewModel->Get("Title").Value.AsString();
}

// ----- Scalars ---------------------------------------------------------------------------------------------------------------------

void ListOfScalars()
{
    Fixture_t fixture;
    ViewModel_t vm;

    std::vector<std::string> lines = {"alpha", "beta"};
    std::vector<int> numbers       = {10, 20, 30};
    std::deque<double> doubles     = {1.5, 2.5};
    std::array<bool, 2> flags      = {true, false};
    const std::vector<int> fixed   = {7, 8, 9, 10};

    CHECK(vm.List("Lines", &lines));
    CHECK(vm.List("Numbers", &numbers));
    CHECK(vm.List("Doubles", &doubles));
    CHECK(vm.List("Flags", &flags));
    CHECK(vm.List("Fixed", &fixed));

    const GetResult_t get = vm.Get("Lines");
    CHECK(get.Ok() && get.Value.Type() == ValueType_e::List);

    const IList_t *list = get.Value.AsList();
    CHECK(list != nullptr && list->Count() == 2);
    CHECK(list->At(0) == Value_t("alpha") && list->At(1) == Value_t("beta"));
    CHECK(list->At(2).IsNull());

    // The key of a scalar is its index (it has no identity).
    CHECK(list->KeyAt(0) == Value_t(0) && list->KeyAt(1) == Value_t(1));
    CHECK(list->KeyAt(2).IsNull());

    // The list reads the container: no copy.
    lines.push_back("gamma");
    lines[0] = "ALPHA";
    CHECK(list->Count() == 3 && list->At(0) == Value_t("ALPHA") && list->At(2) == Value_t("gamma"));
    lines.clear();
    CHECK(list->Count() == 0 && list->At(0).IsNull());

    CHECK(vm.Get("Numbers").Value.AsList()->At(2) == Value_t(30));
    CHECK(vm.Get("Doubles").Value.AsList()->At(1) == Value_t(2.5));
    CHECK(vm.Get("Flags").Value.AsList()->At(0) == Value_t(true));
    CHECK(vm.Get("Fixed").Value.AsList()->Count() == 4);

    // A list is read-only.
    CHECK(vm.Set("Numbers", 5) == Status_e::ReadOnly);

    CHECK(fixture.Errors.empty());
}

void ListOfScalarsInAMap()
{
    Fixture_t fixture;
    ViewModel_t vm;

    std::map<std::string, int> scores = {{"bob", 2}, {"carol", 3}};
    std::map<int, std::string> names  = {{5, "five"}, {1, "one"}};
    CHECK(vm.List("Scores", &scores));
    CHECK(vm.List("Names", &names));

    const IList_t *list = vm.Get("Scores").Value.AsList();
    CHECK(list->Count() == 2);
    CHECK(list->At(0) == Value_t(2) && list->KeyAt(0) == Value_t("bob"));
    CHECK(list->At(1) == Value_t(3) && list->KeyAt(1) == Value_t("carol"));

    scores["alice"] = 9; // Sorted first: the keys of the others did not change.
    CHECK(list->Count() == 3 && list->KeyAt(0) == Value_t("alice") && list->KeyAt(1) == Value_t("bob") && list->KeyAt(2) == Value_t("carol"));
    CHECK(list->At(0) == Value_t(9) && list->At(1) == Value_t(2));

    const IList_t *byNumber = vm.Get("Names").Value.AsList();
    CHECK(byNumber->KeyAt(0) == Value_t(1) && byNumber->KeyAt(0).Type() == ValueType_e::Int && byNumber->At(1) == Value_t("five"));

    CHECK(list->At(3).IsNull() && list->KeyAt(3).IsNull());
}

// ----- A std::vector of objects --------------------------------------------------------------------------------------------------------

void VectorOfViewModels()
{
    Fixture_t fixture;
    ResetCounters();
    {
        Catalog_t catalog;
        catalog.Items = {MakeItem(10, "first"), MakeItem(20, "second"), MakeItem(30, "third")};

        const GetResult_t get = catalog.Get("Items");
        CHECK(get.Ok() && get.Value.Type() == ValueType_e::List);
        const IList_t *list = get.Value.AsList();

        CHECK(list->Count() == 3);
        CHECK(TitleAt(*list, 0) == "first" && TitleAt(*list, 1) == "second" && TitleAt(*list, 2) == "third");
        CHECK(list->KeyAt(0) == Value_t(10) && list->KeyAt(1) == Value_t(20) && list->KeyAt(2) == Value_t(30));
        CHECK(list->At(3).IsNull() && list->KeyAt(3).IsNull());
        CHECK(g_Created == 3);

        // The ViewModel is kept: reading again creates nothing and gives the same object.
        ViewModel_t *second = list->At(1).AsViewModel();
        for (int i = 0; i < 5; ++i)
            CHECK(list->At(1).AsViewModel() == second && list->Count() == 3);
        CHECK(g_Created == 3);

        // The ViewModel of an element reads and writes the element itself.
        CHECK(second->Get("Id").Value == Value_t(20));
        CHECK(second->Set("Title", "SECOND") == Status_e::Ok && catalog.Items[1].Title == "SECOND");
        CHECK(second->Set("Done", true) == Status_e::Ok && catalog.Items[1].Done);
        CHECK(second->Set("Id", 5) == Status_e::ReadOnly);
        catalog.Items[1].Title = "again";
        CHECK(TitleAt(*list, 1) == "again");

        // Each element has its own ViewModel.
        CHECK(list->At(0).AsViewModel() != list->At(1).AsViewModel());
        CHECK(fixture.Errors.empty());
    }
    CHECK(g_Created == g_Destroyed);
}

void VectorInsertionAndRemovalKeepStableKeys()
{
    Fixture_t fixture;
    ResetCounters();
    {
        Catalog_t catalog;
        catalog.Items.reserve(16); // No reallocation: the elements shift in place.
        catalog.Items = {MakeItem(1, "one"), MakeItem(2, "two"), MakeItem(3, "three")};

        const IList_t *list = catalog.Get("Items").Value.AsList();
        CHECK(list->Count() == 3);
        for (size_t i = 0; i < 3; ++i)
            CHECK(list->At(i).AsViewModel() != nullptr);

        // Insertion at the front: the elements move one position, the keys follow the elements.
        catalog.Items.insert(catalog.Items.begin(), MakeItem(0, "zero"));
        CHECK(list->Count() == 4);
        CHECK(list->KeyAt(0) == Value_t(0) && list->KeyAt(1) == Value_t(1) && list->KeyAt(2) == Value_t(2) && list->KeyAt(3) == Value_t(3));
        CHECK(TitleAt(*list, 0) == "zero" && TitleAt(*list, 1) == "one" && TitleAt(*list, 2) == "two" && TitleAt(*list, 3) == "three");

        // Removal of the middle: the keys of the others are unchanged and the ViewModels show the right elements.
        catalog.Items.erase(catalog.Items.begin() + 1);
        CHECK(list->Count() == 3);
        CHECK(list->KeyAt(0) == Value_t(0) && list->KeyAt(1) == Value_t(2) && list->KeyAt(2) == Value_t(3));
        CHECK(TitleAt(*list, 0) == "zero" && TitleAt(*list, 1) == "two" && TitleAt(*list, 2) == "three");

        // Writing through the ViewModel of a shifted element writes the right element.
        CHECK(list->At(1).AsViewModel()->Set("Done", true) == Status_e::Ok);
        CHECK(!catalog.Items[0].Done && catalog.Items[1].Done && !catalog.Items[2].Done);

        // The elements that are gone lose their ViewModel when the list is counted.
        const int aliveBefore = g_Created - g_Destroyed;
        catalog.Items.clear();
        CHECK(list->Count() == 0);
        CHECK(g_Created - g_Destroyed == 0 && aliveBefore > 0);
        CHECK(fixture.Errors.empty());
    }
    CHECK(g_Created == g_Destroyed);
}

void VectorReallocationMakesNewViewModels()
{
    Fixture_t fixture;
    ResetCounters();

    Catalog_t catalog;
    catalog.Items       = {MakeItem(1, "one")};
    const IList_t *list = catalog.Get("Items").Value.AsList();
    CHECK(TitleAt(*list, 0) == "one");

    // Grow until the vector reallocates: the elements moved, the old ViewModel would point to freed memory. The list notices and makes another one.
    const Item_t *before = &catalog.Items[0];
    while (&catalog.Items[0] == before)
        catalog.Items.push_back(MakeItem(static_cast<int>(catalog.Items.size()) + 1, "more"));

    CHECK(list->Count() == catalog.Items.size());
    CHECK(TitleAt(*list, 0) == "one");
    CHECK(catalog.Items[0].Id == 1 && list->KeyAt(0) == Value_t(1));
    CHECK(list->At(0).AsViewModel()->Set("Title", "moved") == Status_e::Ok && catalog.Items[0].Title == "moved");
    CHECK(fixture.Errors.empty());
}

void ConstContainerAndScalarProjection()
{
    Fixture_t fixture;
    ResetCounters();

    ViewModel_t vm;
    const std::vector<Item_t> items = {MakeItem(1, "one"), MakeItem(2, "two")};
    CHECK(vm.List("ReadOnlyItems", &items, [](const Item_t &item) { return std::make_unique<ConstItemViewModel_t>(item); }, [](const Item_t &item) { return item.Id; }));

    // A projection: the adapter gives a scalar. The key is the index.
    CHECK(vm.List("Titles", &items, [](const Item_t &item) { return item.Title; }));
    // A projection with a key.
    CHECK(vm.List("TitlesById", &items, [](const Item_t &item) { return item.Title; }, [](const Item_t &item) { return item.Id; }));

    const IList_t *readOnly = vm.Get("ReadOnlyItems").Value.AsList();
    CHECK(TitleAt(*readOnly, 1) == "two" && readOnly->KeyAt(1) == Value_t(2));
    CHECK(readOnly->At(1).AsViewModel()->Set("Title", "x") == Status_e::ReadOnly);

    const IList_t *titles = vm.Get("Titles").Value.AsList();
    CHECK(titles->Count() == 2 && titles->At(0) == Value_t("one") && titles->KeyAt(1) == Value_t(1));

    const IList_t *byId = vm.Get("TitlesById").Value.AsList();
    CHECK(byId->At(1) == Value_t("two") && byId->KeyAt(1) == Value_t(2));
    CHECK(fixture.Errors.empty());
}

void StringKeys()
{
    Fixture_t fixture;
    ViewModel_t vm;

    std::vector<Item_t> items = {MakeItem(1, "alpha"), MakeItem(2, "a long title that does not fit in a small string")};
    CHECK(vm.List(
        "Items",
        &items,
        [](Item_t &item) { return std::make_unique<ItemViewModel_t>(item); },
        [](const Item_t &item) -> const std::string & { return item.Title; })); // A key by reference: no copy to compare it.

    const IList_t *list = vm.Get("Items").Value.AsList();
    CHECK(list->KeyAt(0) == Value_t("alpha") && list->KeyAt(0).Type() == ValueType_e::String);
    CHECK(list->KeyAt(1) == Value_t("a long title that does not fit in a small string"));

    // The title is the key: changing it is another element for the list, and the ViewModel is made again for it.
    CHECK(list->At(0).AsViewModel() != nullptr);
    items[0].Title = "renamed";
    CHECK(list->KeyAt(0) == Value_t("renamed"));
    CHECK(list->At(0).AsViewModel() != nullptr && list->At(0).AsViewModel()->Get("Title").Value == Value_t("renamed"));
}

// ----- A std::map ------------------------------------------------------------------------------------------------------------------------

struct Player_t
{
    std::string Name;
    int Level = 0;
};

class PlayerViewModel_t : public ViewModel_t
{
  public:
    explicit PlayerViewModel_t(Player_t &playerData)
    {
        ++g_Created;
        Property("Name", &playerData.Name);
        Property("Level", &playerData.Level);
    }

    ~PlayerViewModel_t() override { ++g_Destroyed; }
};

void MapOfViewModels()
{
    Fixture_t fixture;
    ResetCounters();
    {
        std::map<std::string, Player_t> players;
        players["bob"]   = Player_t{"Bob", 2};
        players["carol"] = Player_t{"Carol", 3};

        ViewModel_t vm;
        std::vector<std::string> createdFor;
        CHECK(vm.List(
            "Players",
            &players,
            [&createdFor](const std::string &key, Player_t &playerData)
            {
                createdFor.push_back(key);
                return std::make_unique<PlayerViewModel_t>(playerData);
            }));

        const IList_t *list = vm.Get("Players").Value.AsList();
        CHECK(list->Count() == 2);
        CHECK(list->KeyAt(0) == Value_t("bob") && list->KeyAt(1) == Value_t("carol"));
        CHECK(list->At(0).AsViewModel()->Get("Name").Value == Value_t("Bob"));
        CHECK(list->At(1).AsViewModel()->Get("Level").Value == Value_t(3));
        CHECK(list->At(2).IsNull());

        ViewModel_t *carol = list->At(1).AsViewModel();
        CHECK(carol->Set("Level", 4) == Status_e::Ok && players["carol"].Level == 4);

        // Stable keys after an insertion that sorts first: the positions shift, the keys do not, and the ViewModels of the others are kept.
        players["alice"] = Player_t{"Alice", 1};
        CHECK(list->Count() == 3);
        CHECK(list->KeyAt(0) == Value_t("alice") && list->KeyAt(1) == Value_t("bob") && list->KeyAt(2) == Value_t("carol"));
        CHECK(list->At(0).AsViewModel()->Get("Name").Value == Value_t("Alice"));
        CHECK(list->At(1).AsViewModel()->Get("Name").Value == Value_t("Bob"));
        CHECK(list->At(2).AsViewModel() == carol); // The same ViewModel for the same element.
        CHECK(createdFor.size() == 3);

        // Removal: the keys of the others are unchanged and the ViewModel of the erased element is dropped when counting.
        players.erase("bob");
        CHECK(list->Count() == 2);
        CHECK(list->KeyAt(0) == Value_t("alice") && list->KeyAt(1) == Value_t("carol"));
        CHECK(list->At(1).AsViewModel() == carol && list->At(1).AsViewModel()->Get("Name").Value == Value_t("Carol"));
        CHECK(g_Created - g_Destroyed == 2 && createdFor.size() == 3);

        // The same key back: a new element, a new ViewModel.
        players["bob"] = Player_t{"Robert", 7};
        CHECK(list->Count() == 3 && list->KeyAt(1) == Value_t("bob") && list->At(1).AsViewModel()->Get("Name").Value == Value_t("Robert"));
        CHECK(createdFor.size() == 4 && createdFor.back() == "bob");
        CHECK(fixture.Errors.empty());
    }
    CHECK(g_Created == g_Destroyed);
}

void MapWithIntegerKeysAndProjection()
{
    Fixture_t fixture;
    ViewModel_t vm;

    std::map<int, Player_t> byId;
    byId[20] = Player_t{"Twenty", 1};
    byId[10] = Player_t{"Ten", 2};

    CHECK(vm.List("Names", &byId, [](const int &, const Player_t &playerData) { return playerData.Name; }));

    const IList_t *list = vm.Get("Names").Value.AsList();
    CHECK(list->Count() == 2 && list->At(0) == Value_t("Ten") && list->At(1) == Value_t("Twenty"));
    CHECK(list->KeyAt(0) == Value_t(10) && list->KeyAt(0).Type() == ValueType_e::Int && list->KeyAt(1) == Value_t(20));
}

// ----- Errors and declarations ---------------------------------------------------------------------------------------------------------

void ExceptionsOfTheAdapterAreReported()
{
    Fixture_t fixture;
    ViewModel_t vm;

    std::vector<Item_t> items = {MakeItem(1, "one"), MakeItem(2, "two")};
    bool throwInCreate        = true;
    bool throwInKey           = false;

    CHECK(vm.List(
        "Items",
        &items,
        [&](Item_t &item) -> std::unique_ptr<ViewModel_t>
        {
            if (throwInCreate)
                throw std::runtime_error("create failed");
            return std::make_unique<ItemViewModel_t>(item);
        },
        [&](const Item_t &item) -> int
        {
            if (throwInKey)
                throw std::runtime_error("key failed");
            return item.Id;
        }));

    const IList_t *list = vm.Get("Items").Value.AsList();
    CHECK(list->Count() == 2);
    CHECK(list->At(0).IsNull());
    CHECK(fixture.Errors.size() == 1 && fixture.Errors[0] == "create failed");

    // Nothing was kept: when the adapter works again, the element is there.
    throwInCreate = false;
    CHECK(TitleAt(*list, 0) == "one");

    throwInKey = true;
    CHECK(list->KeyAt(1).IsNull());
    CHECK(list->At(0).IsNull()); // The key is read to recognize the ViewModel.
    CHECK(fixture.Errors.size() == 3 && fixture.Errors[1] == "key failed" && fixture.Errors[2] == "key failed");

    throwInKey = false;
    CHECK(list->KeyAt(1) == Value_t(2) && TitleAt(*list, 0) == "one");
}

// A list is read on every frame: the exception of an adapter is reported the first time for an element, then not again until it works for that element.
void ExceptionsOfTheAdapterAreReportedOncePerElement()
{
    Fixture_t fixture;
    ViewModel_t vm;

    std::vector<Item_t> items = {MakeItem(1, "one"), MakeItem(2, "two")};
    items.reserve(8); // No reallocation: the elements keep their ViewModels.
    bool throwInCreate = true;
    bool throwInKey    = false;
    CHECK(vm.List(
        "Items",
        &items,
        [&](Item_t &item) -> std::unique_ptr<ViewModel_t>
        {
            if (throwInCreate)
                throw std::runtime_error("create failed");
            return std::make_unique<ItemViewModel_t>(item);
        },
        [&](const Item_t &item) -> int
        {
            if (throwInKey)
                throw std::runtime_error("key failed");
            return item.Id;
        }));

    const IList_t *list = vm.Get("Items").Value.AsList();
    for (int frame = 0; frame < 5; ++frame)
    {
        CHECK(list->Count() == 2);
        CHECK(list->At(0).IsNull() && list->At(1).IsNull());
        CHECK(list->KeyAt(0) == Value_t(1)); // Reading the key does not make the adapter work.
    }
    CHECK(fixture.Errors.size() == 2); // One per element.

    // Elements that work are not reported, another element that fails is.
    throwInCreate = false;
    CHECK(TitleAt(*list, 0) == "one" && TitleAt(*list, 1) == "two");
    throwInCreate = true;
    items.push_back(MakeItem(3, "three"));
    CHECK(list->Count() == 3);
    for (int frame = 0; frame < 3; ++frame)
    {
        CHECK(TitleAt(*list, 0) == "one"); // Still has its ViewModel.
        CHECK(list->At(2).IsNull());
    }
    CHECK(fixture.Errors.size() == 3);

    // The key function: once per element too, and a recovered element is reported again when it fails again.
    throwInCreate = false;
    throwInKey    = true;
    for (int frame = 0; frame < 3; ++frame)
    {
        CHECK(list->KeyAt(1).IsNull());
        CHECK(list->At(1).IsNull());
    }
    CHECK(fixture.Errors.size() == 4);
    throwInKey = false;
    CHECK(list->KeyAt(1) == Value_t(2) && TitleAt(*list, 1) == "two");
    throwInKey = true;
    CHECK(list->KeyAt(1).IsNull() && list->KeyAt(1).IsNull());
    CHECK(fixture.Errors.size() == 5);
    throwInKey = false;

    // A std::map reports once per key, and a projection once per list.
    std::map<std::string, Item_t> named = {{"a", MakeItem(1, "ay")}, {"b", MakeItem(2, "bee")}};
    bool throwInMap                     = true;
    ViewModel_t other;
    CHECK(other.List(
        "Named",
        &named,
        [&](const std::string &, Item_t &item) -> std::unique_ptr<ViewModel_t>
        {
            if (throwInMap)
                throw std::runtime_error("map failed");
            return std::make_unique<ItemViewModel_t>(item);
        }));
    const IList_t *namedList = other.Get("Named").Value.AsList();
    fixture.Errors.clear();
    for (int frame = 0; frame < 4; ++frame)
    {
        CHECK(namedList->Count() == 2);
        CHECK(namedList->At(0).IsNull() && namedList->At(1).IsNull());
    }
    CHECK(fixture.Errors.size() == 2);
    throwInMap = false;
    CHECK(namedList->At(0).AsViewModel() != nullptr);
    throwInMap = true;
    named["c"] = MakeItem(3, "see");
    CHECK(namedList->At(2).IsNull() && namedList->At(2).IsNull());
    CHECK(fixture.Errors.size() == 3);

    std::vector<Item_t> projected = {MakeItem(1, "one"), MakeItem(2, "two")};
    bool throwInProjection        = true;
    ViewModel_t third;
    CHECK(third.List(
        "Titles",
        &projected,
        [&](const Item_t &item) -> std::string
        {
            if (throwInProjection)
                throw std::runtime_error("projection failed");
            return item.Title;
        },
        [](const Item_t &item) { return item.Id; }));
    const IList_t *titles = third.Get("Titles").Value.AsList();
    fixture.Errors.clear();
    for (int frame = 0; frame < 4; ++frame)
        CHECK(titles->At(0).IsNull() && titles->At(1).IsNull());
    CHECK(fixture.Errors.size() == 2);
    throwInProjection = false;
    CHECK(titles->At(0) == Value_t("one"));
}

void DeclarationErrors()
{
    Fixture_t fixture;
    ViewModel_t vm;

    std::vector<int> numbers          = {1};
    std::vector<int> *none            = nullptr;
    std::map<std::string, int> *noMap = nullptr;

    CHECK(!vm.List("Missing", none));
    CHECK(!vm.List("MissingMap", noMap));
    CHECK(!vm.List("NullList", static_cast<const IList_t *>(nullptr)));
    CHECK(!vm.List("NullShared", std::shared_ptr<const IList_t>()));
    CHECK(!vm.Child("NullChild", static_cast<ViewModel_t *>(nullptr)));
    CHECK(!vm.Child("NullSharedChild", std::shared_ptr<ViewModel_t>()));
    CHECK(!vm.Child("Self", &vm));

    CHECK(vm.List("Numbers", &numbers));
    CHECK(!vm.List("Numbers", &numbers));                         // Already used.
    CHECK(!vm.List("1Numbers", &numbers));                        // Not an identifier.
    CHECK(!vm.List("A.B", &numbers));                             // Not an identifier.
    CHECK(!vm.Child("Numbers", std::make_shared<ViewModel_t>())); // Already used.
    CHECK(vm.Members().size() == 1);
}

// A list implemented by the host.
class HostList_t final : public IList_t
{
  public:
    size_t Count() const override { return 2; }
    Value_t At(size_t index) const override { return index < 2 ? Value_t(static_cast<int>(index) + 100) : Value_t(); }
    Value_t KeyAt(size_t index) const override { return index < 2 ? Value_t("k"s + std::to_string(index)) : Value_t(); }
};

void ListsImplementedByTheHost()
{
    Fixture_t fixture;
    HostList_t hostList;
    ViewModel_t vm;

    CHECK(vm.List("Borrowed", &hostList));
    CHECK(vm.List("Shared", std::make_shared<HostList_t>()));

    CHECK(vm.Get("Borrowed").Value.AsList() == &hostList);
    const IList_t *shared = vm.Get("Shared").Value.AsList();
    CHECK(shared != nullptr && shared != &hostList && shared->Count() == 2 && shared->At(1) == Value_t(101) && shared->KeyAt(1) == Value_t("k1"));
}

// ----- Nested ViewModels ---------------------------------------------------------------------------------------------------------------

struct Settings_t : ViewModel_t
{
    Settings_t() { Property("Volume", &Volume); }
    int Volume = 5;
};

struct Owner_t : ViewModel_t
{
    Owner_t()
    {
        Child("Settings", &Settings);
        Child("Shared", Shared);
        Child("Selected", [this]() { return Selected; });
    }

    Settings_t Settings;
    std::shared_ptr<Settings_t> Shared = std::make_shared<Settings_t>();
    Settings_t *Selected               = nullptr;
};

void NestedViewModels()
{
    Fixture_t fixture;

    Owner_t owner;
    owner.Shared->Volume = 9;

    const GetResult_t settings = owner.Get("Settings");
    CHECK(settings.Ok() && settings.Value.Type() == ValueType_e::ViewModel && settings.Value.AsViewModel() == &owner.Settings);
    CHECK(settings.Value.AsViewModel()->Get("Volume").Value == Value_t(5));
    CHECK(owner.Get("Shared").Value.AsViewModel() == owner.Shared.get());
    CHECK(owner.Get("Shared").Value.AsViewModel()->Get("Volume").Value == Value_t(9));

    // A getter that gives nothing: a null value (nothing selected).
    CHECK(owner.Get("Selected").Ok() && owner.Get("Selected").Value.IsNull());
    owner.Selected = &owner.Settings;
    CHECK(owner.Get("Selected").Value.AsViewModel() == &owner.Settings);

    // Read-only, and described.
    CHECK(owner.Set("Settings", 1) == Status_e::ReadOnly);
    CHECK(
        owner.Describe() ==
        R"({"Properties":[{"Name":"Settings","Type":"ViewModel","ReadOnly":true},{"Name":"Shared","Type":"ViewModel","ReadOnly":true},{"Name":"Selected","Type":"ViewModel","ReadOnly":true}],"Commands":[]})");

    // The shared child lives as long as the property.
    std::weak_ptr<Settings_t> weak = owner.Shared;
    CHECK(!weak.expired());
}

void ListDescribe()
{
    Fixture_t fixture;
    Catalog_t catalog;

    CHECK(catalog.Describe() == R"({"Properties":[{"Name":"Items","Type":"List","ReadOnly":true}],"Commands":[]})");
}

// ----- Keys ----------------------------------------------------------------------------------------------------------------------------

void KeyOrdering()
{
    std::map<Value_t, int, ListKeyLess_t> byKey;
    byKey[Value_t("b")] = 1;
    byKey[Value_t(7)]   = 2;
    byKey[Value_t("a")] = 3;
    byKey[Value_t(-3)]  = 4;
    byKey[Value_t("b")] = 5; // The same key.
    byKey[Value_t("")]  = 6;
    byKey[Value_t(100)] = 7;

    CHECK(byKey.size() == 6);

    std::vector<int> order;
    for (const auto &entry : byKey)
        order.push_back(entry.second);

    // -3, 7, 100, "", "a", "b"
    CHECK((order == std::vector<int>{4, 2, 7, 6, 3, 5}));

    // Anything that is not a key is "equal" and after the keys.
    const ListKeyLess_t less;
    CHECK(less(Value_t(1), Value_t("a")) && !less(Value_t("a"), Value_t(1)));
    CHECK(less(Value_t("a"), Value_t()) && !less(Value_t(), Value_t("a")));
    CHECK(!less(Value_t(), Value_t()) && !less(Value_t(true), Value_t()));
}

struct TestCase_t
{
    const char *Name;
    void (*Function)();
};

#define TEST_CASE(name) {#name, &name}

const TestCase_t g_Tests[] = {
    TEST_CASE(ListOfScalars),
    TEST_CASE(ListOfScalarsInAMap),
    TEST_CASE(VectorOfViewModels),
    TEST_CASE(VectorInsertionAndRemovalKeepStableKeys),
    TEST_CASE(VectorReallocationMakesNewViewModels),
    TEST_CASE(ConstContainerAndScalarProjection),
    TEST_CASE(StringKeys),
    TEST_CASE(MapOfViewModels),
    TEST_CASE(MapWithIntegerKeysAndProjection),
    TEST_CASE(ExceptionsOfTheAdapterAreReported),
    TEST_CASE(ExceptionsOfTheAdapterAreReportedOncePerElement),
    TEST_CASE(DeclarationErrors),
    TEST_CASE(ListsImplementedByTheHost),
    TEST_CASE(NestedViewModels),
    TEST_CASE(ListDescribe),
    TEST_CASE(KeyOrdering),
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

    std::printf("collection_test: %d failed check(s)\n", g_Failures);
    return g_Failures == 0 ? 0 : 1;
}
