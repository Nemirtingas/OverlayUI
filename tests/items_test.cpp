// ItemsControl and ListBox (the template instances, their keys, the clipping, the selection, the saved state, the errors).

#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <initializer_list>
#include <map>
#include <set>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

// ----- The model -------------------------------------------------------------------------------------------------------------------------

struct Item_t
{
    int Id = 0;
    std::string Title;
};

struct ItemViewModel_t : ViewModel_t
{
    explicit ItemViewModel_t(Item_t &item)
    {
        Property("Id", &item.Id);
        Property("Title", &item.Title);
    }
};

// A list of the host (not one of the adapters): At throws on demand.
struct HostList_t final : IList_t
{
    size_t Count() const override
    {
        if (ThrowInCount)
            throw std::runtime_error("count failed");
        return 3;
    }

    Value_t At(size_t index) const override
    {
        if (ThrowInAt)
            throw std::runtime_error("at failed");
        return Value_t("element" + std::to_string(index));
    }

    Value_t KeyAt(size_t index) const override { return Value_t(index); }

    bool ThrowInAt    = true;
    bool ThrowInCount = false;
};

// A list whose keys are given by the test.
struct KeysList_t final : IList_t
{
    size_t Count() const override { return Keys.size(); }
    Value_t At(size_t index) const override { return Value_t("element" + std::to_string(index)); }
    Value_t KeyAt(size_t index) const override { return Keys[index]; }

    std::vector<Value_t> Keys;
};

struct Main_t : ViewModel_t
{
    Main_t()
    {
        List("Items", &Items, [](Item_t &item) { return std::make_unique<ItemViewModel_t>(item); }, [](const Item_t &item) { return item.Id; });
        List("Named", &Named, [](const std::string &, Item_t &item) { return std::make_unique<ItemViewModel_t>(item); });
        List("Words", &Words);
        List(
            "Fragile",
            &Fragile,
            [this](Item_t &item) -> std::unique_ptr<ViewModel_t>
            {
                if (FailCreate)
                    throw std::runtime_error("create failed");
                return std::make_unique<ItemViewModel_t>(item);
            },
            [](const Item_t &item) { return item.Id; });
        List("Host", &Host);
        List("Keys", &KeyedList);
        Property("Selected", &Selected);
        Property("SelectedWord", &SelectedWord);
        Property("Prefix", &Prefix);
        Property("Summary", &Summary);
        // Adds 100 elements to the vector that the lists walk: it reallocates, and the element ViewModels of the lists point into the old storage.
        Command(
            "Grow",
            [this]()
            {
                ++GrowCount;
                for (int index = 0; index < 100; ++index)
                    Items.push_back({static_cast<int>(1000 + Items.size()), "grown"});
            });
        Command(
            "Open",
            [this](const Value_t &parameter)
            {
                ++OpenCount;
                OpenedParameter = parameter;
                if (ViewModel_t *viewModel = parameter.AsViewModel())
                    OpenedTitle = viewModel->Get("Title").Value.AsString();
            },
            [](const Value_t &parameter) { return parameter.TryAsInt().value_or(0) != 3; });
    }

    std::vector<Item_t> Items = {{1, "one"}, {2, "two"}, {3, "three"}};
    std::map<std::string, Item_t> Named;
    std::vector<std::string> Words = {"alpha", "beta", "gamma"};
    std::vector<Item_t> Fragile    = {{1, "one"}, {2, "two"}};
    HostList_t Host;
    KeysList_t KeyedList;
    int Selected = -1;
    std::string SelectedWord;
    std::string Prefix  = "prefix";
    std::string Summary = "summary";
    bool FailCreate     = false;

    int GrowCount = 0;
    int OpenCount = 0;
    Value_t OpenedParameter;
    std::string OpenedTitle;
};

// ----- Host controls ---------------------------------------------------------------------------------------------------------------------

int g_LiveNotes    = 0;
int g_LiveCounted  = 0;
int g_CountedDraws  = 0; // OnDraw calls of Counted_t
int g_FailInit     = 0;
bool g_EraseNow    = false;
Main_t *g_ErasedIn = nullptr;

// A check box and a title: a template with a state of its own (what the user toggled).
class Note_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Note_t> &type) { type.Property("Title", &Note_t::_Title); }

    Note_t() { ++g_LiveNotes; }
    ~Note_t() override { --g_LiveNotes; }

    bool Checked() const { return _Checked; }

    void SaveState(ControlState_t &state) const override
    {
        Control_t::SaveState(state);
        if (_Checked)
            state.Set("Checked", Value_t(true));
    }

    void RestoreState(const ControlState_t &state) override
    {
        Control_t::RestoreState(state);
        if (const Value_t *checked = state.Find("Checked"))
            _Checked = checked->AsBool();
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        ImGui::BeginGroup();
        ImGui::Checkbox("##check", &_Checked);
        ImGui::SameLine();
        ImGui::TextUnformatted(_Title.Get(context.Binding()).c_str());
        ImGui::EndGroup();
    }

  private:
    Bound_t<std::string> _Title;
    bool _Checked = false;
};

// A line of text that counts its instances and remembers what it showed.
class Counted_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Counted_t> &type) { type.Property("Title", &Counted_t::_Title); }

    Counted_t() { ++g_LiveCounted; }
    ~Counted_t() override { --g_LiveCounted; }

    const std::string &LastTitle() const { return _LastTitle; }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        ++g_CountedDraws;
        _LastTitle = _Title.Get(context.Binding());
        ImGui::TextUnformatted(_LastTitle.c_str());
    }

  private:
    Bound_t<std::string> _Title;
    std::string _LastTitle;
};

// Cannot be created while g_FailInit is set.
class Fragile_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Fragile_t> &type) { type.Property("Title", &Fragile_t::_Title); }

  protected:
    void OnInitialized() override
    {
        if (g_FailInit != 0)
            throw std::runtime_error("cannot initialize");
    }

    void OnDraw(const DrawContext_t &context) override { ImGui::TextUnformatted(_Title.Get(context.Binding()).c_str()); }

  private:
    Bound_t<std::string> _Title;
};

// Erases the last element of the list of the model, once, while the list is being drawn (what a command run by a button would do).
class Eraser_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Eraser_t> &) {}

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        if (g_EraseNow && g_ErasedIn != nullptr && !g_ErasedIn->Items.empty())
        {
            g_EraseNow = false;
            g_ErasedIn->Items.pop_back();
        }
        ImGui::TextUnformatted("eraser");
    }
};

struct Fixture_t : QueueFixture_t
{
    Fixture_t()
    {
        CHECK(Controls.Register<Note_t>("Note"));
        CHECK(Controls.Register<Counted_t>("Counted"));
        CHECK(Controls.Register<Fragile_t>("Fragile"));
        CHECK(Controls.Register<Eraser_t>("Eraser"));
        CHECK(Controls.Register<Probe_t>("Probe"));
        g_ProbeSource = nullptr;
        g_ProbeSeen   = -1;
        Registry.Register("Main", Model);
        g_FailInit = 0;
        g_EraseNow = false;
        g_ErasedIn = Model.get();
        Frame({}); // The font is ready after the first frame.
    }

    ~Fixture_t()
    {
        g_ErasedIn    = nullptr;
        g_ProbeSource = nullptr;
    }

    std::unique_ptr<View_t> Load(std::string id, std::string_view json)
    {
        ViewLoadResult_t result = ViewLoader_t(Controls, &Converters).Load(std::move(id), json);
        if (!result.Ok())
            PrintErrors(result.Errors);
        CHECK(result.Ok());
        return std::move(result.View);
    }

    std::vector<LoadError_t> LoadErrors(std::string_view json)
    {
        ViewLoadResult_t result = ViewLoader_t(Controls, &Converters).Load("Errors", json);
        CHECK(!result.Ok());
        return result.Errors;
    }

    void Frame(std::initializer_list<View_t *> views)
    {
        Context.RunFrame(
            [&]()
            {
                for (View_t *view : views)
                    view->Draw(Value_t::FromViewModel(Model.get()), &Registry);
            });
    }

    void Frames(View_t &view, int count)
    {
        for (int i = 0; i < count; ++i)
            Frame({&view});
    }

    void Click(ImVec2 point, View_t &view)
    {
        ImGuiIO &io = ImGui::GetIO();
        io.AddMousePosEvent(point.x, point.y);
        Frame({&view});
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Frame({&view});
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        Frame({&view});
    }

    // Two clicks in a row, fast and on the same point: a double click.
    void DoubleClick(ImVec2 point, View_t &view)
    {
        ImGuiIO &io = ImGui::GetIO();
        io.AddMousePosEvent(point.x, point.y);
        Frame({&view});
        for (int click = 0; click < 2; ++click)
        {
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            Frame({&view});
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            Frame({&view});
        }
    }

    // The mouse leaves the display: nothing is hovered.
    void ParkMouse(View_t &view)
    {
        ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        Frame({&view});
    }

    // The instances of the template of the control named `name`, in the order of the list, as the control gives them to its tools.
    std::vector<const Control_t *> Instances(View_t &view, std::string_view name)
    {
        std::vector<const Control_t *> instances;
        const Control_t *list = view.FindByName(name);
        CHECK(list != nullptr);
        if (list != nullptr)
        {
            list->ForEachChild(
                BindingContext_t(Value_t::FromViewModel(Model.get()), &Registry),
                [&](const Control_t &child, const BindingContext_t &) { instances.push_back(&child); });
        }
        return instances;
    }

    ControlRegistry_t Controls;
    ConverterRegistry_t Converters;
    ViewModelRegistry_t Registry;
    std::shared_ptr<Main_t> Model = std::make_shared<Main_t>();
    ImGuiTestContext_t Context;
};

// ----- Views ----------------------------------------------------------------------------------------------------------------------------

// A window around `content`.
std::string InWindow(const std::string &content)
{
    return R"({"Type": "Window", "Name": "W", "Title": "Items", "Position": [0, 0], "Size": [500, 400], "Flags": ["NoCollapse", "NoMove"], "Content": )" + content + "}";
}

std::string ItemsView(const std::string &itemTemplate, const std::string &properties = "", const std::string &items = "{Binding Items}")
{
    return InWindow(R"({"Type": "ItemsControl", "Name": "List", "Items": ")" + items + "\"," + properties + R"( "ItemTemplate": )" + itemTemplate + "}");
}

const char *const kNote = R"({"Type": "Note", "Name": "Note", "Title": "{Binding Title}"})";
const char *const kText = R"({"Type": "Text", "Name": "Title", "Text": "{Binding Title}"})";

std::string ListBoxControl(const std::string &properties, const std::string &items = "{Binding Items}", const std::string &itemTemplate = kText)
{
    return R"({"Type": "ListBox", "Name": "Box", "Width": 300, "Height": 150, "Items": ")" + items + "\"," + properties + R"( "ItemTemplate": )" + itemTemplate + "}";
}

std::string ListBoxView(const std::string &properties, const std::string &items = "{Binding Items}", const std::string &itemTemplate = kText)
{
    return InWindow(ListBoxControl(properties, items, itemTemplate));
}

// `content` followed by a Probe, in a window.
std::string WithProbe(const std::string &content)
{
    return InWindow(R"({"Type": "StackPanel", "Children": [)" + content + R"(, {"Type": "Probe"}]})");
}

float TextWidth(const std::string &text)
{
    return ImGui::CalcTextSize(text.c_str()).x;
}

bool Near(float a, float b, float tolerance = 0.5f)
{
    return std::fabs(a - b) < tolerance;
}

ImVec2 CheckboxCenter(const Control_t &note)
{
    return ImVec2(note.LastRect().Min.x + ImGui::GetFrameHeight() * 0.5f, note.LastRect().Min.y + ImGui::GetFrameHeight() * 0.5f);
}

// Inside the first characters of the text of a row: on the row, not on a widget.
ImVec2 RowPoint(const Control_t &instance)
{
    return ImVec2(instance.LastRect().Min.x + 3.0f, instance.LastRect().Center().y);
}

const ControlSnapshot_t *FindSnapshot(const ControlSnapshot_t &control, std::string_view name)
{
    if (control.Name == name)
        return &control;
    for (const ControlSnapshot_t &child : control.Children)
    {
        if (const ControlSnapshot_t *found = FindSnapshot(child, name))
            return found;
    }
    return nullptr;
}

const PropertySnapshot_t *FindProperty(const ControlSnapshot_t &control, std::string_view name)
{
    for (const PropertySnapshot_t &property : control.Properties)
    {
        if (property.Name == name)
            return &property;
    }
    return nullptr;
}

// The top edge of what was drawn with the color of a selected row (ImGuiCol_Header) in the last frame, and how many corners had it. The mouse must be away:
// a hovered row has another color.
struct Highlight_t
{
    float Top    = 0.0f;
    size_t Count = 0;
};

Highlight_t FindHighlight()
{
    const ImU32 color = ImGui::GetColorU32(ImGuiCol_Header);
    Highlight_t highlight;
    highlight.Top = FLT_MAX;

    const ImDrawData *data = ImGui::GetDrawData();
    for (int list = 0; data != nullptr && list < data->CmdLists.Size; ++list)
    {
        for (const ImDrawVert &vertex : data->CmdLists[list]->VtxBuffer)
        {
            if (vertex.col == color)
            {
                ++highlight.Count;
                highlight.Top = (std::min)(highlight.Top, vertex.pos.y);
            }
        }
    }
    return highlight;
}

// True when exactly one row is highlighted and it is the one of `instance` (the highlight starts half a spacing above the row).
bool IsOnlyHighlighted(const Control_t &instance)
{
    const Highlight_t highlight = FindHighlight();
    return highlight.Count == 4 && Near(highlight.Top, instance.LastRect().Min.y - std::floor(ImGui::GetStyle().ItemSpacing.y * 0.5f), 1.0f);
}

bool NothingHighlighted()
{
    return FindHighlight().Count == 0;
}

// ----- ItemsControl --------------------------------------------------------------------------------------------------------------------

void ElementsAreDrawnWithTheTemplate()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Items", ItemsView(kText));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    std::vector<const Control_t *> instances = fixture.Instances(*view, "List");
    CHECK(instances.size() == 3);
    if (instances.size() != 3)
        return;

    // One below the other, each with its element.
    CHECK(instances[0]->LastRect().Min.x == instances[1]->LastRect().Min.x);
    CHECK(instances[1]->LastRect().Min.y > instances[0]->LastRect().Max.y - 0.5f && instances[2]->LastRect().Min.y > instances[1]->LastRect().Max.y - 0.5f);
    CHECK(Near(instances[0]->LastRect().Width(), TextWidth("one")) && Near(instances[2]->LastRect().Width(), TextWidth("three")));
    const Control_t *list = view->FindByName("List");
    CHECK(list->LastRect().Contains(instances[2]->LastRect().Min) && Near(list->LastRect().Min.y, instances[0]->LastRect().Min.y));

    // The instances follow the model, with the same objects.
    fixture.Model->Items[1].Title = "a much longer title";
    fixture.Frame({view.get()});
    CHECK(Near(instances[1]->LastRect().Width(), TextWidth("a much longer title")));
    CHECK(fixture.Instances(*view, "List") == instances);

    // The name of the template is a scope of its own: it does not clash with the view's.
    CHECK(view->FindByName("Title") == nullptr);
    CHECK(fixture.Errors.empty());
}

void HorizontalElementsShareALine()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Items", ItemsView(kText, R"("Orientation": "Horizontal",)"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const std::vector<const Control_t *> instances = fixture.Instances(*view, "List");
    CHECK(instances.size() == 3);
    if (instances.size() != 3)
        return;

    CHECK(instances[0]->LastRect().Min.y == instances[1]->LastRect().Min.y && instances[1]->LastRect().Min.y == instances[2]->LastRect().Min.y);
    CHECK(instances[1]->LastRect().Min.x > instances[0]->LastRect().Max.x && instances[2]->LastRect().Min.x > instances[1]->LastRect().Max.x);
}

void TheContextOfAnInstanceIsItsElement()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(
        "Context",
        ItemsView(
            R"({"Type": "StackPanel", "Orientation": "Horizontal", "Children": [
                {"Type": "Text", "Text": "{Binding Title}"},
                {"Type": "Text", "Text": "{Binding Prefix, Source=Parent}"},
                {"Type": "Text", "Text": "{Binding Summary, Source=Root}"}]})"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const ControlSnapshot_t snapshot = view->Snapshot(Value_t::FromViewModel(fixture.Model.get()), &fixture.Registry);
    const ControlSnapshot_t *list    = FindSnapshot(snapshot, "List");
    CHECK(list != nullptr && list->Children.size() == 3);
    if (list == nullptr || list->Children.size() != 3)
        return;

    CHECK(FindProperty(list->Children[1].Children[0], "Text")->Value == Value_t("two"));
    CHECK(FindProperty(list->Children[1].Children[1], "Text")->Value == Value_t("prefix"));
    CHECK(FindProperty(list->Children[2].Children[2], "Text")->Value == Value_t("summary"));
    CHECK(list->Children[0].Type == "StackPanel" && list->Children[0].LastDrawnFrame == ImGui::GetFrameCount());

    // The list itself: its own properties, and no template in them.
    const PropertySnapshot_t *items = FindProperty(*list, "Items");
    CHECK(items != nullptr && items->IsBound && items->Value.Type() == ValueType_e::List);
    CHECK(FindProperty(*list, "ItemTemplate") == nullptr);
    CHECK(fixture.Errors.empty());
}

void ElementsOfAnyKindOfListAreDrawn()
{
    Fixture_t fixture;
    // A list of strings: the element is the string, `{Binding .}`.
    std::unique_ptr<View_t> view = fixture.Load("Words", ItemsView(R"({"Type": "Text", "Text": "{Binding .}"})", "", "{Binding Words}"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const ControlSnapshot_t snapshot = view->Snapshot(Value_t::FromViewModel(fixture.Model.get()), &fixture.Registry);
    const ControlSnapshot_t *list    = FindSnapshot(snapshot, "List");
    CHECK(list != nullptr && list->Children.size() == 3);
    if (list != nullptr && list->Children.size() == 3)
        CHECK(FindProperty(list->Children[0], "Text")->Value == Value_t("alpha") && FindProperty(list->Children[2], "Text")->Value == Value_t("gamma"));

    // A std::map with string keys.
    fixture.Model->Named          = {{"b", {2, "bee"}}, {"a", {1, "ay"}}};
    std::unique_ptr<View_t> named = fixture.Load("Named", ItemsView(kText, "", "{Binding Named}"));
    fixture.Frames(*named, 2);
    const std::vector<const Control_t *> instances = fixture.Instances(*named, "List");
    CHECK(instances.size() == 2 && Near(instances[0]->LastRect().Width(), TextWidth("ay")) && Near(instances[1]->LastRect().Width(), TextWidth("bee")));
    CHECK(fixture.Errors.empty());
}

void InstancesFollowTheirElementsWhenTheListChanges()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Items", ItemsView(kNote));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    std::vector<const Control_t *> instances = fixture.Instances(*view, "List");
    CHECK(instances.size() == 3 && g_LiveNotes == 3);
    if (instances.size() != 3)
        return;

    // The user checks the box of the second element.
    const Note_t *second = static_cast<const Note_t *>(instances[1]);
    fixture.Click(CheckboxCenter(*second), *view);
    CHECK(second->Checked() && !static_cast<const Note_t *>(instances[0])->Checked() && !static_cast<const Note_t *>(instances[2])->Checked());

    // An element is inserted in front: the instance of "two" is now third, and still checked. (The vector reallocated: the ViewModels of the
    // elements are all new.)
    fixture.Model->Items.insert(fixture.Model->Items.begin(), Item_t{0, "zero"});
    fixture.Frame({view.get()});
    std::vector<const Control_t *> after = fixture.Instances(*view, "List");
    CHECK(after.size() == 4 && g_LiveNotes == 4);
    if (after.size() != 4)
        return;
    CHECK(after[2] == second && second->Checked());
    CHECK(after[0] != instances[0] && !static_cast<const Note_t *>(after[0])->Checked());
    CHECK(after[1] == instances[0] && after[3] == instances[2]);
    // ...and it is drawn under the same ImGui identifier: still hovered where it moved to.
    CHECK(Near(second->LastRect().Min.y, after[1]->LastRect().Max.y + ImGui::GetStyle().ItemSpacing.y, 1.0f));

    // An element is removed: its instance is destroyed, the others are kept.
    fixture.Model->Items.erase(fixture.Model->Items.begin() + 2); // "two"
    fixture.Frame({view.get()});
    CHECK(g_LiveNotes == 3);
    after = fixture.Instances(*view, "List");
    CHECK(after.size() == 3 && after[0] != second && after[1] == instances[0] && after[2] == instances[2]);

    // The same element comes back: a new instance, without the state.
    fixture.Model->Items.insert(fixture.Model->Items.begin() + 2, Item_t{2, "two"});
    fixture.Frame({view.get()});
    after = fixture.Instances(*view, "List");
    CHECK(after.size() == 4 && !static_cast<const Note_t *>(after[2])->Checked() && g_LiveNotes == 4);

    // The list is emptied, then the view is destroyed: nothing is left.
    fixture.Model->Items.clear();
    fixture.Frame({view.get()});
    CHECK(g_LiveNotes == 0 && fixture.Instances(*view, "List").empty());
    fixture.Model->Items = {{1, "one"}};
    fixture.Frame({view.get()});
    CHECK(g_LiveNotes == 1);
    view.reset();
    CHECK(g_LiveNotes == 0);
    CHECK(fixture.Errors.empty());
}

void AListMissingFromTheDataShowsNothing()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Items", ItemsView(kNote, "", "{Binding Missing}"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 5);
    CHECK(g_LiveNotes == 0);
    CHECK(fixture.Errors.size() == 1 && fixture.Count("Missing") == 1); // The binding reports it, once.

    // A value that is not a list is reported by the control, once.
    std::unique_ptr<View_t> notAList = fixture.Load("NotAList", ItemsView(kNote, "", "{Binding Summary}"));
    fixture.Frames(*notAList, 5);
    CHECK(g_LiveNotes == 0 && fixture.Count("not a list") == 1);
}

void StateIsSavedUnderTheKeyOfTheElement()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Items", ItemsView(kNote));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    std::vector<const Control_t *> instances = fixture.Instances(*view, "List");
    CHECK(instances.size() == 3);
    if (instances.size() != 3)
        return;
    fixture.Click(CheckboxCenter(*instances[1]), *view);

    const ViewState_t state = view->SaveState();
    CHECK(state.count("List") == 1);
    if (state.count("List") != 1)
        return;
    const ControlState_t &saved = state.at("List");
    CHECK(saved.Entries().size() == 1 && saved.Find("i2/Note/Checked") != nullptr && *saved.Find("i2/Note/Checked") == Value_t(true));

    // A replacement whose list lost its first element: the state is restored before its first frame, and waits for the instance of the element.
    std::unique_ptr<View_t> replacement = fixture.Load("Items", ItemsView(kNote));
    fixture.Model->Items.erase(fixture.Model->Items.begin());
    replacement->RestoreState(state);
    view.reset();
    fixture.Frames(*replacement, 2);
    std::vector<const Control_t *> restored = fixture.Instances(*replacement, "List");
    CHECK(restored.size() == 2 && static_cast<const Note_t *>(restored[0])->Checked() && !static_cast<const Note_t *>(restored[1])->Checked());

    // The state of an element that has no instance (yet) is kept, to be saved again.
    ControlState_t waiting;
    waiting.Set("i99/Note/Checked", Value_t(true));
    ViewState_t waitingState;
    waitingState.emplace("List", waiting);
    replacement->RestoreState(waitingState);
    const ViewState_t again = replacement->SaveState();
    CHECK(again.count("List") == 1 && again.at("List").Find("i99/Note/Checked") != nullptr && again.at("List").Find("i2/Note/Checked") != nullptr);
    fixture.Model->Items.push_back({99, "ninety nine"});
    fixture.Frame({replacement.get()});
    restored = fixture.Instances(*replacement, "List");
    CHECK(restored.size() == 3 && static_cast<const Note_t *>(restored[2])->Checked());

    // Restored after the first frame: applied to the instances that exist (the model is now 2, 3 and 99).
    std::unique_ptr<View_t> late = fixture.Load("Items", ItemsView(kNote));
    fixture.Frames(*late, 2);
    restored = fixture.Instances(*late, "List");
    CHECK(restored.size() == 3 && !static_cast<const Note_t *>(restored[0])->Checked());
    late->RestoreState(state);
    CHECK(static_cast<const Note_t *>(restored[0])->Checked() && !static_cast<const Note_t *>(restored[1])->Checked() && !static_cast<const Note_t *>(restored[2])->Checked());
    CHECK(fixture.Errors.empty());
}

void TheKeysOfTheStateAreUnambiguous()
{
    Fixture_t fixture;
    // Two keys, one a prefix of the other once the separator is counted.
    fixture.Model->Named         = {{"a", {1, "a"}}, {"a/b", {2, "a/b"}}};
    std::unique_ptr<View_t> view = fixture.Load("Named", ItemsView(kNote, "", "{Binding Named}"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    std::vector<const Control_t *> instances = fixture.Instances(*view, "List");
    CHECK(instances.size() == 2);
    if (instances.size() != 2)
        return;
    fixture.Click(CheckboxCenter(*instances[1]), *view); // "a/b"

    const ViewState_t state = view->SaveState();
    CHECK(state.count("List") == 1 && state.at("List").Entries().size() == 1 && state.at("List").Find("sa%2Fb/Note/Checked") != nullptr);

    std::unique_ptr<View_t> replacement = fixture.Load("Named", ItemsView(kNote, "", "{Binding Named}"));
    replacement->RestoreState(state);
    fixture.Frames(*replacement, 2);
    instances = fixture.Instances(*replacement, "List");
    CHECK(instances.size() == 2 && !static_cast<const Note_t *>(instances[0])->Checked() && static_cast<const Note_t *>(instances[1])->Checked());
}

void ALongListOnlyInstantiatesWhatIsVisible()
{
    Fixture_t fixture;
    fixture.Model->Items.clear();
    for (int i = 0; i < 10000; ++i)
        fixture.Model->Items.push_back({i, "item " + std::to_string(i)});

    const float height           = ImGui::GetTextLineHeightWithSpacing();
    const std::string properties = R"("ItemHeight": )" + std::to_string(height) + ",";
    std::unique_ptr<View_t> view = fixture.Load("Long", ItemsView(R"({"Type": "Counted", "Title": "{Binding Title}"})", properties));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 3);
    const int visible = g_LiveCounted;
    CHECK(visible > 5 && visible < 60);

    // The elements that are there are at their place: one height apart from the first.
    std::vector<const Control_t *> instances = fixture.Instances(*view, "List");
    CHECK(static_cast<int>(instances.size()) == visible);
    CHECK(static_cast<const Counted_t *>(instances[0])->LastTitle() == "item 0" && static_cast<const Counted_t *>(instances[3])->LastTitle() == "item 3");
    CHECK(Near(instances[3]->LastRect().Min.y - instances[0]->LastRect().Min.y, 3.0f * height, 1.0f));

    // The group covers the whole list, so the scrollbar is right.
    const Control_t *list = view->FindByName("List");
    CHECK(list->LastRect().Height() > 9999.0f * height);

    // Scrolling: other elements, and their instances are made, the others destroyed (the count stays small).
    ImGui::GetIO().AddMousePosEvent(100.0f, 150.0f);
    fixture.Frame({view.get()});
    for (int i = 0; i < 20; ++i)
    {
        ImGui::GetIO().AddMouseWheelEvent(0.0f, -3.0f);
        fixture.Frame({view.get()});
    }
    fixture.Frames(*view, 2);
    instances = fixture.Instances(*view, "List");
    CHECK(!instances.empty() && static_cast<const Counted_t *>(instances[0])->LastTitle() != "item 0");
    CHECK(g_LiveCounted < 60 && static_cast<int>(instances.size()) == g_LiveCounted);

    // The element at the top is where its index says (the clipper counts on the height).
    const std::string &firstTitle = static_cast<const Counted_t *>(instances[0])->LastTitle();
    const int firstIndex          = std::stoi(firstTitle.substr(5));
    CHECK(Near(instances[0]->LastRect().Min.y - list->LastRect().Min.y, firstIndex * height, 1.0f));

    // The list is replaced by a short one: back to the elements it has.
    fixture.Model->Items.resize(3);
    fixture.Frames(*view, 2);
    CHECK(g_LiveCounted == 3);
    view.reset();
    CHECK(g_LiveCounted == 0);
    CHECK(fixture.Errors.empty());
}

void ClippingNeedsAFixedHeightAndEnoughElements()
{
    Fixture_t fixture;
    fixture.Model->Items.clear();
    for (int i = 0; i < 100; ++i)
        fixture.Model->Items.push_back({i, "item " + std::to_string(i)});

    const char *const counted    = R"({"Type": "Counted", "Title": "{Binding Title}"})";
    const std::string heightProp = R"("ItemHeight": )" + std::to_string(ImGui::GetTextLineHeightWithSpacing()) + ",";

    // No fixed height: everything is instantiated.
    {
        std::unique_ptr<View_t> view = fixture.Load("NoHeight", ItemsView(counted));
        fixture.Frames(*view, 2);
        CHECK(g_LiveCounted == 100);
    }
    CHECK(g_LiveCounted == 0);

    // A fixed height and more than the threshold (64 by default): only the visible ones.
    {
        std::unique_ptr<View_t> view = fixture.Load("Clipped", ItemsView(counted, heightProp));
        fixture.Frames(*view, 2);
        CHECK(g_LiveCounted > 0 && g_LiveCounted < 50);
    }

    // A higher threshold: not clipped, but the elements still have their height.
    {
        std::unique_ptr<View_t> view = fixture.Load("Threshold", ItemsView(counted, heightProp + R"("ClipThreshold": 200,)"));
        fixture.Frames(*view, 2);
        CHECK(g_LiveCounted == 100);
        const std::vector<const Control_t *> instances = fixture.Instances(*view, "List");
        CHECK(instances.size() == 100 && Near(instances[10]->LastRect().Min.y - instances[0]->LastRect().Min.y, 10.0f * ImGui::GetTextLineHeightWithSpacing(), 1.0f));
    }

    // Horizontal lists are never clipped.
    {
        std::unique_ptr<View_t> view = fixture.Load("Horizontal", ItemsView(counted, heightProp + R"("Orientation": "Horizontal",)"));
        fixture.Frames(*view, 2);
        CHECK(g_LiveCounted == 100);
    }
}

// The offset of every instance drawn in the last frame from the top of the list, by its title.
std::map<std::string, float> DrawnOffsets(Fixture_t &fixture, View_t &view)
{
    std::map<std::string, float> offsets;
    const Control_t *list = view.FindByName("List");
    for (const Control_t *instance : fixture.Instances(view, "List"))
        if (instance->LastDrawnFrame() == ImGui::GetFrameCount())
            offsets[static_cast<const Counted_t *>(instance)->LastTitle()] = instance->LastRect().Min.y - list->LastRect().Min.y;
    return offsets;
}

void AVariableHeightListOnlyDrawsWhatIsVisible()
{
    Fixture_t fixture;
    fixture.Model->Items.clear();
    // Elements of one or three lines.
    for (int i = 0; i < 200; ++i)
        fixture.Model->Items.push_back({i, "item " + std::to_string(i) + (i % 5 == 0 ? "\nsecond\nthird" : "")});

    const char *const counted = R"({"Type": "Counted", "Title": "{Binding Title}"})";
    // The reference: the same list, never clipped.
    std::unique_ptr<View_t> whole = fixture.Load("Whole", ItemsView(counted, R"("ClipThreshold": 1000,)"));
    fixture.Frames(*whole, 2);
    const float wholeHeight                   = whole->FindByName("List")->LastRect().Height();
    const std::map<std::string, float> layout = DrawnOffsets(fixture, *whole);
    CHECK(layout.size() == 200);
    whole.reset();

    std::unique_ptr<View_t> view = fixture.Load("Clipped", ItemsView(counted)); // 200 > ClipThreshold (64), no ItemHeight
    if (view == nullptr)
        return;
    fixture.Frames(*view, 3);
    g_CountedDraws = 0;
    fixture.Frame({view.get()});
    // The visible elements and a few hidden ones measured again (200 / 16), not the 200.
    CHECK(g_CountedDraws > 5 && g_CountedDraws < 60);
    // The hidden ones keep their instance (and their state).
    CHECK(g_LiveCounted == 200);
    // They keep their place: the list is as tall as the whole one, and what is drawn is where the whole list draws it.
    const Control_t *list = view->FindByName("List");
    CHECK(Near(list->LastRect().Height(), wholeHeight, 1.0f));
    std::map<std::string, float> drawn = DrawnOffsets(fixture, *view);
    CHECK(drawn.count("item 0\nsecond\nthird") == 1);
    for (const auto &entry : drawn)
        CHECK(Near(entry.second, layout.at(entry.first), 1.0f));

    // Scrolling: the elements that come into view are drawn at their place.
    ImGui::GetIO().AddMousePosEvent(100.0f, 150.0f);
    fixture.Frame({view.get()});
    for (int i = 0; i < 20; ++i)
    {
        ImGui::GetIO().AddMouseWheelEvent(0.0f, -3.0f);
        fixture.Frame({view.get()});
    }
    fixture.Frames(*view, 2);
    drawn = DrawnOffsets(fixture, *view);
    CHECK(!drawn.empty());
    bool sawScrolled = false;
    for (const auto &entry : drawn)
    {
        CHECK(Near(entry.second, layout.at(entry.first), 1.0f));
        sawScrolled = sawScrolled || entry.second > 400.0f;
    }
    CHECK(sawScrolled);

    // An element that grows out of sight: the list takes its new height within 16 frames.
    fixture.Model->Items[199].Title = "item 199\nnow\nfive\nlines\nlong";
    fixture.Frames(*view, 17);
    CHECK(Near(list->LastRect().Height(), wholeHeight + 4.0f * ImGui::GetTextLineHeight(), 1.0f));
    CHECK(fixture.Errors.empty());
}

// A scaled theme gives fractional sizes, and ImGui truncates positions toward zero (upward for an element above a scrolled window): the same element
// takes a pixel more or less depending on where it starts. Scrolled far down and left alone, the list must not move from a frame to the next while
// the hidden elements are measured again in turn.
void AVariableHeightListScrolledDownStaysStill()
{
    Fixture_t fixture;
    fixture.Model->Items.clear();
    for (int i = 0; i < 200; ++i)
        fixture.Model->Items.push_back({i, "item " + std::to_string(i) + (i % 5 == 0 ? "\nsecond\nthird" : "")});

    ImGuiStyle &style      = ImGui::GetStyle();
    const ImVec2 spacing   = style.ItemSpacing;
    style.ItemSpacing.y    = 4.37f;
    std::unique_ptr<View_t> view =
        fixture.Load("Still", ItemsView(R"({"Type": "Counted", "Title": "{Binding Title}"})"));
    if (view != nullptr)
    {
        fixture.Frames(*view, 3);
        ImGui::GetIO().AddMousePosEvent(100.0f, 150.0f);
        fixture.Frame({view.get()});
        for (int i = 0; i < 300; ++i)
        {
            ImGui::GetIO().AddMouseWheelEvent(0.0f, -5.0f);
            fixture.Frame({view.get()});
        }
        fixture.Frames(*view, 20); // more than a round of measures

        // Two rounds of measures (16 frames each): the height of the list and the place of what is drawn do not change.
        const Control_t *list = view->FindByName("List");
        const float height    = list->LastRect().Height();
        const auto offsets    = DrawnOffsets(fixture, *view);
        CHECK(!offsets.empty() && offsets.count("item 199") == 1);
        int moved = 0;
        for (int frame = 0; frame < 32; ++frame)
        {
            fixture.Frame({view.get()});
            if (list->LastRect().Height() != height)
                ++moved;
            for (const auto &entry : DrawnOffsets(fixture, *view))
                if (offsets.count(entry.first) == 1 && offsets.at(entry.first) != entry.second)
                    ++moved;
        }
        CHECK(moved == 0);
    }
    style.ItemSpacing = spacing;
    CHECK(fixture.Errors.empty());
}

// Dragging the scrollbar jumps anywhere in the list: elements of several controls are measured at positive and negative ordinates, where ImGui truncates
// the other way, and each control can gain or lose a pixel. The height of the list (what the scrollbar maps the mouse to) must not change.
void AVariableHeightListKeepsItsHeightWhileTheScrollbarIsDragged()
{
    Fixture_t fixture;
    fixture.Model->Items.clear();
    for (int i = 0; i < 200; ++i)
        fixture.Model->Items.push_back({i, "item " + std::to_string(i)});

    ImGuiStyle &style    = ImGui::GetStyle();
    const ImVec2 spacing = style.ItemSpacing;
    style.ItemSpacing.y  = 4.37f;
    std::string lines;
    for (int line = 0; line < 12; ++line)
        lines += std::string(line == 0 ? "" : ", ") + R"({"Type": "Counted", "Title": "{Binding Title}"})";
    std::unique_ptr<View_t> view = fixture.Load("Drag", ItemsView(R"({"Type": "StackPanel", "Children": [)" + lines + "]}"));
    if (view != nullptr)
    {
        const auto frameAt = [&](float scroll)
        {
            fixture.Context.RunFrame(
                [&]()
                {
                    if (scroll >= 0.0f)
                        ImGui::SetNextWindowScroll(ImVec2(0.0f, scroll));
                    view->Draw(Value_t::FromViewModel(fixture.Model.get()), &fixture.Registry);
                });
        };
        for (int i = 0; i < 40; ++i)
            frameAt(-1.0f);
        const Control_t *list = view->FindByName("List");
        const float height    = list->LastRect().Height();
        std::set<float> heights; // Whole pixels: the top of the list has the fraction of the scroll.
        // Back and forth over the whole list, in uneven steps, as a hand drags.
        for (int step = 0; step < 400; ++step)
        {
            const float phase = static_cast<float>((step * 37) % 200) / 200.0f;
            frameAt(phase * (height - 300.0f));
            heights.insert(std::round(list->LastRect().Height()));
        }
        if (heights.size() != 1)
        {
            std::fprintf(stderr, "  initial %.1f, while dragged:", height);
            for (float value : heights)
                std::fprintf(stderr, " %.1f", value);
            std::fprintf(stderr, "\n");
        }
        CHECK(heights.size() == 1);
        CHECK(heights.size() == 1 && *heights.begin() == std::round(height));
    }
    style.ItemSpacing = spacing;
    CHECK(fixture.Errors.empty());
}

void AFixedHeightGivesEveryElementThatHeight()
{
    Fixture_t fixture;
    const float height = ImGui::GetTextLineHeightWithSpacing() * 3.0f;
    // The instance is one line, the height is three: the elements are three lines apart.
    std::unique_ptr<View_t> view = fixture.Load("Fixed", ItemsView(kText, R"("ItemHeight": )" + std::to_string(height) + ","));
    fixture.Frames(*view, 2);
    const std::vector<const Control_t *> instances = fixture.Instances(*view, "List");
    CHECK(
        instances.size() == 3 && Near(instances[1]->LastRect().Min.y - instances[0]->LastRect().Min.y, height, 1.0f) &&
        Near(instances[2]->LastRect().Min.y - instances[1]->LastRect().Min.y, height, 1.0f));
}

void AListChangedWhileItIsDrawnStopsThePass()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Erase", ItemsView(R"({"Type": "StackPanel", "Children": [{"Type": "Note", "Title": "{Binding Title}"}, {"Type": "Eraser"}]})"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    CHECK(g_LiveNotes == 3);

    // The first instance erases the last element: the other instances are not drawn in that frame (their elements may not be where the indices say).
    g_EraseNow = true;
    fixture.Frame({view.get()});
    CHECK(!g_EraseNow && fixture.Model->Items.size() == 2);
    CHECK(g_LiveNotes == 3); // No sweep after a pass that stopped.

    fixture.Frame({view.get()});
    CHECK(g_LiveNotes == 2);
    CHECK(fixture.Errors.empty());
}

// ----- Errors ----------------------------------------------------------------------------------------------------------------------------

void AFailingListIsReportedOnce()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Bad", ItemsView(R"({"Type": "Counted", "Title": "{Binding .}"})", "", "{Binding Host}"));
    if (view == nullptr)
        return;

    for (int i = 0; i < 10; ++i)
        fixture.Frame({view.get()});
    CHECK(fixture.Count("at failed") == 1 && fixture.Errors.size() == 1);
    CHECK(g_LiveCounted == 0);

    // It works again: the elements are there. Failing again is reported again.
    fixture.Model->Host.ThrowInAt = false;
    fixture.Frames(*view, 3);
    CHECK(g_LiveCounted == 3 && fixture.Errors.size() == 1);
    fixture.Model->Host.ThrowInAt = true;
    fixture.Frames(*view, 5);
    CHECK(fixture.Count("at failed") == 2 && fixture.Errors.size() == 2);
    CHECK(g_LiveCounted == 0);

    // The count itself: reported once, the instances are kept.
    fixture.Model->Host.ThrowInAt = false;
    fixture.Frames(*view, 2);
    CHECK(g_LiveCounted == 3);
    fixture.Model->Host.ThrowInCount = true;
    fixture.Frames(*view, 5);
    CHECK(fixture.Count("count failed") == 1 && g_LiveCounted == 3);
}

void AnAdapterThatThrowsIsReportedOnce()
{
    Fixture_t fixture;
    fixture.Model->FailCreate    = true;
    std::unique_ptr<View_t> view = fixture.Load("Adapter", ItemsView(R"({"Type": "Counted", "Title": "{Binding Title}"})", "", "{Binding Fragile}"));
    if (view == nullptr)
        return;

    for (int i = 0; i < 10; ++i)
        fixture.Frame({view.get()});
    CHECK(g_LiveCounted == 0);
    CHECK(fixture.Count("create failed") == 2); // Once per element (the adapter reports, the control only skips them).

    fixture.Model->FailCreate = false;
    fixture.Frames(*view, 2);
    CHECK(g_LiveCounted == 2);
    CHECK(fixture.Errors.size() == 2);
}

void BadKeysAreReportedOnce()
{
    Fixture_t fixture;
    fixture.Model->KeyedList.Keys = {Value_t(1), Value_t(1), Value_t(2.5), Value_t(7)};
    std::unique_ptr<View_t> view  = fixture.Load("Keys", ItemsView(R"({"Type": "Counted", "Title": "{Binding .}"})", "", "{Binding Keys}"));
    if (view == nullptr)
        return;

    for (int i = 0; i < 10; ++i)
        fixture.Frame({view.get()});
    CHECK(g_LiveCounted == 2); // The first element with the key 1, and the key 7.
    CHECK(fixture.Count("same key") == 1 && fixture.Count("no key") == 1 && fixture.Errors.size() == 2);

    // Fixed: nothing more is reported; broken again: reported again.
    fixture.Model->KeyedList.Keys = {Value_t(1), Value_t(2), Value_t("three"), Value_t(7)};
    fixture.Frames(*view, 3);
    CHECK(g_LiveCounted == 4 && fixture.Errors.size() == 2);
    fixture.Model->KeyedList.Keys = {Value_t(1), Value_t(1)};
    fixture.Frames(*view, 3);
    CHECK(fixture.Count("same key") == 2);
}

void ATemplateThatCannotBeInstantiatedIsReportedOnce()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Fragile", ItemsView(R"({"Type": "Fragile", "Title": "{Binding Title}"})"));
    if (view == nullptr)
        return;

    g_FailInit = 1;
    for (int i = 0; i < 10; ++i)
        fixture.Frame({view.get()});
    CHECK(fixture.Count("cannot create an item") == 1 && fixture.Count("cannot initialize") == 1 && fixture.Errors.size() == 1);
    CHECK(fixture.Instances(*view, "List").empty());

    g_FailInit = 0;
    fixture.Frames(*view, 2);
    CHECK(fixture.Instances(*view, "List").size() == 3 && fixture.Errors.size() == 1);
    g_FailInit = 0;
}

void LoadErrorsAreReportedWithTheirPointer()
{
    Fixture_t fixture;

    std::vector<LoadError_t> errors = fixture.LoadErrors(R"({"Type": "ItemsControl"})");
    CHECK(errors.size() == 2 && HasError(errors, LoadErrorKind_e::MissingProperty, ""));
    errors = fixture.LoadErrors(R"({"Type": "ItemsControl", "Items": "{Binding Items}"})");
    CHECK(errors.size() == 1 && errors[0].Kind == LoadErrorKind_e::MissingProperty && errors[0].Message.find("ItemTemplate") != std::string::npos);

    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(R"({"Type": "ItemsControl", "Items": "{Binding Items}", "ItemTemplate": {"Type": "Text", "Txet": "x"}})"),
        LoadErrorKind_e::UnknownProperty,
        "/ItemTemplate/Txet");
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(
            R"({"Type": "ItemsControl", "Items": "{Binding Items}", "ItemTemplate": {"Type": "StackPanel", "Children": [{"Type": "Text", "Name": "A"}, {"Type": "Text", "Name": "A"}]}})"),
        LoadErrorKind_e::DuplicateName,
        "/ItemTemplate/Children/1/Name");
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(R"({"Type": "ItemsControl", "Items": "{Binding Items}", "Orientation": "Diagonal", "ItemTemplate": {"Type": "Text"}})"),
        LoadErrorKind_e::InvalidValue,
        "/Orientation");
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(R"({"Type": "ItemsControl", "Items": "{Binding Items}", "ItemHeight": "{Binding X}", "ItemTemplate": {"Type": "Text"}})"),
        LoadErrorKind_e::NotBindable,
        "/ItemHeight");
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(R"({"Type": "ListBox", "Items": "{Binding Items}", "SelectedIndex": "abc", "ItemTemplate": {"Type": "Text"}})"),
        LoadErrorKind_e::InvalidValue,
        "/SelectedIndex");

    // The controls are described for the tools.
    const std::string description = fixture.Controls.Describe();
    CHECK(description.find(R"("Type":"ItemsControl")") != std::string::npos && description.find(R"("Type":"ListBox")") != std::string::npos);
    CHECK(description.find(R"({"Name":"ItemTemplate","Type":"Control","Content":"Template","Required":true,)") != std::string::npos);
}

// ----- ListBox -------------------------------------------------------------------------------------------------------------------------

void ABoundSelectedIndexIsWrittenAndRead()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Box", ListBoxView(R"("SelectedIndex": "{Binding Selected, Mode=TwoWay}",)"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const Control_t *box = view->FindByName("Box");
    CHECK(Near(box->LastRect().Width(), 300.0f, 1.0f) && Near(box->LastRect().Height(), 150.0f, 1.0f));
    fixture.ParkMouse(*view);
    CHECK(NothingHighlighted());

    std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 3);
    if (rows.size() != 3)
        return;

    // A click on the empty part of a row (to the right of its text) selects it.
    fixture.Click(ImVec2(rows[1]->LastRect().Max.x + 80.0f, rows[1]->LastRect().Center().y), *view);
    CHECK(fixture.Model->Selected == 1);
    fixture.ParkMouse(*view);
    CHECK(IsOnlyHighlighted(*rows[1]));

    fixture.Click(RowPoint(*rows[2]), *view);
    CHECK(fixture.Model->Selected == 2);
    fixture.ParkMouse(*view);
    CHECK(IsOnlyHighlighted(*rows[2]));

    // The model decides too: the index is the selection.
    fixture.Model->Selected = 0;
    fixture.Frame({view.get()});
    CHECK(IsOnlyHighlighted(*rows[0]));
    fixture.Model->Selected = -1;
    fixture.Frame({view.get()});
    CHECK(NothingHighlighted());
    fixture.Model->Selected = 17; // Out of range: nothing selected, nothing reported.
    fixture.Frame({view.get()});
    CHECK(NothingHighlighted() && fixture.Errors.empty());
}

void ABoundSelectedItemFollowsItsElement()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view =
        fixture.Load("Box", ListBoxView(R"("SelectedItem": "{Binding SelectedWord, Mode=TwoWay}",)", "{Binding Words}", R"({"Type": "Text", "Text": "{Binding .}"})"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 3);
    if (rows.size() != 3)
        return;

    fixture.Click(RowPoint(*rows[1]), *view);
    CHECK(fixture.Model->SelectedWord == "beta");
    fixture.ParkMouse(*view);
    CHECK(IsOnlyHighlighted(*rows[1]));

    // An element is inserted in front: the selection is the element, not its index.
    fixture.Model->Words.insert(fixture.Model->Words.begin(), "zero");
    fixture.Frames(*view, 2);
    rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 4 && IsOnlyHighlighted(*rows[2]));

    fixture.Model->SelectedWord = "gamma";
    fixture.Frame({view.get()});
    CHECK(IsOnlyHighlighted(*rows[3]));
    fixture.Model->SelectedWord = "unknown";
    fixture.Frame({view.get()});
    CHECK(NothingHighlighted() && fixture.Errors.empty());
}

void WithoutBindingTheSelectionFollowsTheKeyOfTheElement()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Box", ListBoxView(""));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    fixture.ParkMouse(*view);
    CHECK(NothingHighlighted());
    std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 3);
    if (rows.size() != 3)
        return;

    fixture.Click(RowPoint(*rows[2]), *view); // Id 3.
    fixture.ParkMouse(*view);
    CHECK(IsOnlyHighlighted(*rows[2]));

    fixture.Model->Items.insert(fixture.Model->Items.begin(), Item_t{0, "zero"});
    fixture.Frames(*view, 2);
    rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 4 && IsOnlyHighlighted(*rows[3]));

    // The selection is part of the state kept across a replacement.
    const ViewState_t state = view->SaveState();
    CHECK(state.count("Box") == 1 && state.at("Box").Find("SelectedKey") != nullptr && *state.at("Box").Find("SelectedKey") == Value_t(3));

    std::unique_ptr<View_t> replacement = fixture.Load("Box", ListBoxView(""));
    replacement->RestoreState(state);
    view.reset();
    fixture.Frames(*replacement, 2);
    fixture.ParkMouse(*replacement);
    rows = fixture.Instances(*replacement, "Box");
    CHECK(rows.size() == 4 && IsOnlyHighlighted(*rows[3]));
}

void ALiteralSelectedIndexIsTheInitialSelection()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Box", ListBoxView(R"("SelectedIndex": 1,)"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    fixture.ParkMouse(*view);
    const std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 3 && IsOnlyHighlighted(*rows[1]));
}

void AWidgetInsideARowDoesNotSelectTheRow()
{
    Fixture_t fixture;
    // A row with a check box: clicking the box toggles it without selecting the row; clicking elsewhere selects.
    std::unique_ptr<View_t> view = fixture.Load("Box", ListBoxView(R"("SelectedIndex": "{Binding Selected, Mode=TwoWay}",)", "{Binding Items}", kNote));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 3);
    if (rows.size() != 3)
        return;

    fixture.Click(CheckboxCenter(*rows[1]), *view);
    CHECK(static_cast<const Note_t *>(rows[1])->Checked());
    CHECK(fixture.Model->Selected == -1);

    fixture.Click(ImVec2(rows[1]->LastRect().Max.x + 40.0f, rows[1]->LastRect().Center().y), *view);
    CHECK(fixture.Model->Selected == 1);
}

void ADoubleClickRunsTheCommandWithTheParameter()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view =
        fixture.Load("Box", ListBoxView(R"("SelectedIndex": "{Binding Selected, Mode=TwoWay}", "DoubleClickCommand": "{Binding Open}", "CommandParameter": "{Binding Id}",)"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 3);
    if (rows.size() != 3)
        return;

    // One click only selects.
    fixture.Click(RowPoint(*rows[0]), *view);
    CHECK(fixture.Model->Selected == 0 && fixture.Model->OpenCount == 0);

    // The double click selects and runs the command with the parameter read in the context of the element.
    fixture.DoubleClick(RowPoint(*rows[1]), *view);
    CHECK(fixture.Model->Selected == 1);
    CHECK(fixture.Model->OpenCount == 1 && fixture.Model->OpenedParameter == Value_t(2));
}

// A command of the model runs after the view was drawn, in the same frame: the controls drawn after the one that was clicked still see the model as it was.
void ADoubleClickCommandRunsAfterTheViewWasDrawn()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Box", WithProbe(ListBoxControl(R"("DoubleClickCommand": "{Binding Open}", "CommandParameter": "{Binding Id}",)")));
    if (view == nullptr)
        return;

    g_ProbeSource = [&]() -> int64_t { return fixture.Model->OpenCount; };
    fixture.Frames(*view, 2);
    const std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 3);
    if (rows.size() != 3)
        return;

    // The first click, then the press of the second one: that frame is the double click. The command has run when the frame ends, and the probe, drawn
    // after the list in the same frame, did not see its effect.
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(RowPoint(*rows[1]).x, RowPoint(*rows[1]).y);
    fixture.Frame({view.get()});
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    fixture.Frame({view.get()});
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    fixture.Frame({view.get()});
    CHECK(fixture.Model->OpenCount == 0);

    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    fixture.Frame({view.get()});
    CHECK(fixture.Model->OpenCount == 1);
    CHECK(g_ProbeSeen == 0);

    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    fixture.Frame({view.get()});
    CHECK(g_ProbeSeen == 1);
    CHECK(fixture.Errors.empty());
}

// The case that made the commands deferred: a button of a template whose command adds 100 elements to the std::vector the list walks (the vector
// reallocates). The elements drawn after it in the same frame still read their ViewModels, which point into the old storage: ASan sees it if a command
// runs while the list is drawn.
void AButtonThatGrowsTheListBeingWalkedIsSafe()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(
        "Grow",
        WithProbe(R"({"Type": "ItemsControl", "Name": "List", "Items": "{Binding Items}", "ItemTemplate": {"Type": "StackPanel", "Orientation": "Horizontal", "Children": [
            {"Type": "Button", "Name": "Add", "Text": "Add", "Command": "{Binding Grow, Source=Root}"},
            {"Type": "Text", "Name": "Title", "Text": "{Binding Title}"},
            {"Type": "Text", "Name": "Id", "Text": "{Binding Id}"}]}})"));
    if (view == nullptr)
        return;

    g_ProbeSource = [&]() -> int64_t { return static_cast<int64_t>(fixture.Model->Items.size()); };
    fixture.Frames(*view, 2);
    std::vector<const Control_t *> instances = fixture.Instances(*view, "List");
    CHECK(instances.size() == 3);
    if (instances.size() != 3)
        return;

    // Clicks the button of the first element: the command runs once the frame has been drawn.
    const Control_t *button = instances[0]->Children().empty() ? nullptr : instances[0]->Children()[0].get();
    CHECK(button != nullptr && button->Name() == "Add");
    if (button == nullptr)
        return;

    const ImVec2 point = button->LastRect().Center();
    ImGuiIO &io        = ImGui::GetIO();
    io.AddMousePosEvent(point.x, point.y);
    fixture.Frame({view.get()});
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    fixture.Frame({view.get()});
    CHECK(fixture.Model->GrowCount == 0);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    fixture.Frame({view.get()});

    CHECK(fixture.Model->GrowCount == 1 && fixture.Model->Items.size() == 103);
    CHECK(g_ProbeSeen == 3); // Drawn after the list in the frame of the click: the list still had its three elements.

    // The next frames show the 103 elements, each with its own title and id.
    fixture.Frames(*view, 2);
    CHECK(g_ProbeSeen == 103);
    instances = fixture.Instances(*view, "List");
    CHECK(instances.size() == 103);
    CHECK(fixture.Errors.empty());
}

// The same with the double click of a ListBox, whose parameter is the element (a ViewModel that the growth of the vector makes stale).
void ADoubleClickCommandThatGrowsTheListBeingWalkedIsSafe()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Box", ListBoxView(R"("DoubleClickCommand": "{Binding Grow}",)"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 3);
    if (rows.size() != 3)
        return;

    fixture.DoubleClick(RowPoint(*rows[0]), *view);
    CHECK(fixture.Model->GrowCount == 1 && fixture.Model->Items.size() == 103);
    fixture.Frames(*view, 2);
    CHECK(fixture.Instances(*view, "Box").size() == 103);
    CHECK(fixture.Errors.empty());
}

void ADoubleClickCommandThatCannotExecuteDoesNotRun()
{
    Fixture_t fixture;
    // The command refuses the parameter 3 (see the model).
    fixture.Model->Items         = {{3, "three"}, {4, "four"}};
    std::unique_ptr<View_t> view = fixture.Load("Box", ListBoxView(R"("DoubleClickCommand": "{Binding Open}", "CommandParameter": "{Binding Id}",)"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 2);
    if (rows.size() != 2)
        return;

    fixture.DoubleClick(RowPoint(*rows[0]), *view);
    CHECK(fixture.Model->OpenCount == 0);
    fixture.DoubleClick(RowPoint(*rows[1]), *view);
    CHECK(fixture.Model->OpenCount == 1 && fixture.Model->OpenedParameter == Value_t(4));
    CHECK(fixture.Errors.empty());
}

void WithoutAParameterTheCommandReceivesTheElement()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Box", ListBoxView(R"("DoubleClickCommand": "{Binding Open}",)"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(rows.size() == 3);
    if (rows.size() != 3)
        return;

    fixture.DoubleClick(RowPoint(*rows[1]), *view);
    CHECK(fixture.Model->OpenCount == 1 && fixture.Model->OpenedTitle == "two");
}

void AListBoxOfALongListIsClipped()
{
    Fixture_t fixture;
    fixture.Model->Items.clear();
    for (int i = 0; i < 10000; ++i)
        fixture.Model->Items.push_back({i, "item " + std::to_string(i)});

    const float height           = ImGui::GetTextLineHeightWithSpacing();
    std::unique_ptr<View_t> view = fixture.Load(
        "Box",
        ListBoxView(
            R"("SelectedIndex": "{Binding Selected, Mode=TwoWay}", "ItemHeight": )" + std::to_string(height) + ",",
            "{Binding Items}",
            R"({"Type": "Counted", "Title": "{Binding Title}"})"));
    if (view == nullptr)
        return;

    fixture.Frames(*view, 3);
    CHECK(g_LiveCounted > 5 && g_LiveCounted < 40);

    // A row selects, wherever the list is scrolled to.
    ImGui::GetIO().AddMousePosEvent(100.0f, 100.0f);
    fixture.Frame({view.get()});
    for (int i = 0; i < 10; ++i)
    {
        ImGui::GetIO().AddMouseWheelEvent(0.0f, -3.0f);
        fixture.Frame({view.get()});
    }
    fixture.Frames(*view, 2);
    const std::vector<const Control_t *> rows = fixture.Instances(*view, "Box");
    CHECK(!rows.empty() && static_cast<const Counted_t *>(rows[0])->LastTitle() != "item 0");
    if (rows.empty())
        return;

    const int first = std::stoi(static_cast<const Counted_t *>(rows[0])->LastTitle().substr(5));
    fixture.Click(RowPoint(*rows[2]), *view);
    CHECK(fixture.Model->Selected == first + 2);
    CHECK(g_LiveCounted < 40);
    CHECK(fixture.Errors.empty());
}

const TestCase_t g_Tests[] = {
    TEST_CASE(ElementsAreDrawnWithTheTemplate),
    TEST_CASE(HorizontalElementsShareALine),
    TEST_CASE(TheContextOfAnInstanceIsItsElement),
    TEST_CASE(ElementsOfAnyKindOfListAreDrawn),
    TEST_CASE(InstancesFollowTheirElementsWhenTheListChanges),
    TEST_CASE(AListMissingFromTheDataShowsNothing),
    TEST_CASE(StateIsSavedUnderTheKeyOfTheElement),
    TEST_CASE(TheKeysOfTheStateAreUnambiguous),
    TEST_CASE(ALongListOnlyInstantiatesWhatIsVisible),
    TEST_CASE(ClippingNeedsAFixedHeightAndEnoughElements),
    TEST_CASE(AVariableHeightListOnlyDrawsWhatIsVisible),
    TEST_CASE(AVariableHeightListScrolledDownStaysStill),
    TEST_CASE(AVariableHeightListKeepsItsHeightWhileTheScrollbarIsDragged),
    TEST_CASE(AFixedHeightGivesEveryElementThatHeight),
    TEST_CASE(AListChangedWhileItIsDrawnStopsThePass),
    TEST_CASE(AFailingListIsReportedOnce),
    TEST_CASE(AnAdapterThatThrowsIsReportedOnce),
    TEST_CASE(BadKeysAreReportedOnce),
    TEST_CASE(ATemplateThatCannotBeInstantiatedIsReportedOnce),
    TEST_CASE(LoadErrorsAreReportedWithTheirPointer),
    TEST_CASE(ABoundSelectedIndexIsWrittenAndRead),
    TEST_CASE(ABoundSelectedItemFollowsItsElement),
    TEST_CASE(WithoutBindingTheSelectionFollowsTheKeyOfTheElement),
    TEST_CASE(ALiteralSelectedIndexIsTheInitialSelection),
    TEST_CASE(AWidgetInsideARowDoesNotSelectTheRow),
    TEST_CASE(ADoubleClickRunsTheCommandWithTheParameter),
    TEST_CASE(ADoubleClickCommandRunsAfterTheViewWasDrawn),
    TEST_CASE(AButtonThatGrowsTheListBeingWalkedIsSafe),
    TEST_CASE(ADoubleClickCommandThatGrowsTheListBeingWalkedIsSafe),
    TEST_CASE(ADoubleClickCommandThatCannotExecuteDoesNotRun),
    TEST_CASE(WithoutAParameterTheCommandReceivesTheElement),
    TEST_CASE(AListBoxOfALongListIsClipped),
};

} // namespace

int main()
{
    return RunTests("items_test", g_Tests);
}
