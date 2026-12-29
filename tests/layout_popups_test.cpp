// The layout and popup controls (Grid, StackPanel spacing, TabControl/TabItem, Group, ScrollViewer, Popup, ContextMenu/MenuItem) and the bindable placement of
// Window (X, Y, Width, Height). Every test drives ImGui with input events aimed at LastRect.

#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include OVERLAYUI_IMGUI_INTERNAL_HEADER

#include <cmath>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

// ----- The model -------------------------------------------------------------------------------------------------------------------------

struct Model_t : ViewModel_t
{
    Model_t()
    {
        Property("X", &X);
        Property("Y", &Y);
        Property("W", &W);
        Property("H", &H);
        Property("Tab", &Tab);
        Property("PopupOpen", &PopupOpen);
        Property("ModalOpen", &ModalOpen);
        Property("ShowMore", &ShowMore);
        Property("ShowEvenMore", &ShowEvenMore);
        Property("Muted", &Muted);
        Property("Title", &Title);
        Command(
            "Invite",
            [this](const Value_t &parameter)
            {
                ++Invited;
                LastParameter = parameter.AsString();
            });
        Command("Locked", [this](const Value_t &) { ++LockedRuns; }, [](const Value_t &) { return false; });
        Command("Click", [this](const Value_t &) { ++Clicks; });
    }

    float X = 100.0f, Y = 150.0f, W = 300.0f, H = 200.0f;
    int Tab           = 0;
    bool PopupOpen    = false;
    bool ModalOpen    = false;
    bool ShowMore     = false;
    bool ShowEvenMore = false;
    bool Muted        = false;
    std::string Title = "A title";
    int Invited       = 0;
    int LockedRuns    = 0;
    int Clicks        = 0;
    std::string LastParameter;
};

// ----- Host controls ---------------------------------------------------------------------------------------------------------------------

// Fills the width of its cell: a Grid test measures the cell through it.
class Fill_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Fill_t> &) {}

  protected:
    void OnDraw(const DrawContext_t &) override { ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, 20.0f)); }
};

float g_ScrollY    = -1.0f;
float g_ScrollMaxY = -1.0f;

// Records the scroll of the window it is drawn in.
class ScrollProbe_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<ScrollProbe_t> &) {}

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        g_ScrollY    = ImGui::GetScrollY();
        g_ScrollMaxY = ImGui::GetScrollMaxY();
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
    }
};

// An interactive control: a button that counts its clicks in the ViewModel.
class Btn_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Btn_t> &type) { type.Property("Command", &Btn_t::_Command); }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        if (ImGui::Button("Press"))
        {
            const Value_t command = _Command.Get(context.Binding());
            if (command.AsCommand() != nullptr)
                command.AsCommand()->Execute(Value_t());
        }
    }

  private:
    Bound_t<Value_t> _Command;
};

// ----- Fixture -----------------------------------------------------------------------------------------------------------------------------

struct Fixture_t : QueueFixture_t
{
    Fixture_t()
    {
        CHECK(Controls.Register<Fill_t>("Fill"));
        CHECK(Controls.Register<ScrollProbe_t>("ScrollProbe"));
        CHECK(Controls.Register<Btn_t>("Btn"));
        Registry.Register("Main", Model);
    }

    std::unique_ptr<View_t> Load(std::string id, std::string_view json)
    {
        ViewLoadResult_t result = ViewLoader_t(Controls, &Converters).Load(std::move(id), json);
        if (!result.Ok())
            PrintErrors(result.Errors);
        CHECK(result.Ok());
        return std::move(result.View);
    }

    void Frame()
    {
        Context.RunFrame([&]() { _Current->Draw(Value_t::FromViewModel(Model.get()), &Registry); });
    }

    void Frames(int count)
    {
        for (int i = 0; i < count; ++i)
            Frame();
    }

    // The view the next frames draw.
    void Use(View_t *view) { _Current = view; }

    void Move(ImVec2 point)
    {
        ImGui::GetIO().AddMousePosEvent(point.x, point.y);
        Frame();
    }

    void Button(ImGuiMouseButton button, bool down)
    {
        ImGui::GetIO().AddMouseButtonEvent(button, down);
        Frame();
    }

    // Moves the mouse to `point`, presses and releases `button`, one frame each, then a few more so that what the click opened is laid out.
    void Click(ImVec2 point, ImGuiMouseButton button = ImGuiMouseButton_Left)
    {
        Move(point);
        Button(button, true);
        Button(button, false);
        Frames(3);
    }

    ControlRegistry_t Controls;
    ConverterRegistry_t Converters;
    ViewModelRegistry_t Registry;
    std::shared_ptr<Model_t> Model = std::make_shared<Model_t>();
    ImGuiTestContext_t Context;
    std::unique_ptr<View_t> View;

  private:
    View_t *_Current = nullptr;
};

bool Near(float a, float b, float tolerance = 1.0f)
{
    return std::fabs(a - b) <= tolerance;
}

bool IsDrawnNow(const Control_t *control)
{
    return control != nullptr && control->LastDrawnFrame() == ImGui::GetFrameCount();
}

// Loads `json` and makes it the view of the fixture; null (after a failed check) when it does not load.
View_t *Prepare(Fixture_t &fixture, std::string_view json)
{
    std::unique_ptr<View_t> view = fixture.Load("Test", json);
    fixture.View                 = std::move(view);
    if (fixture.View == nullptr)
        return nullptr;
    fixture.Use(fixture.View.get());
    return fixture.View.get();
}

Control_t *Find(View_t &view, std::string_view name)
{
    Control_t *control = view.FindByName(name);
    CHECK(control != nullptr);
    return control;
}

// ----- Window: bindable position and size ----------------------------------------------------------------------------------------------

const char *const kPlacedWindow = R"({
    "Type": "Window", "Name": "W", "Title": "Placed", "Flags": ["NoCollapse"],
    "X": "{Binding X}", "Y": "{Binding Y}", "Width": "{Binding W}", "Height": "{Binding H}",
    "Content": {"Type": "Text", "Text": "x"}
})";

void AWindowFollowsItsBoundPositionAndSize()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kPlacedWindow);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    const Control_t &window = view->Root();
    CHECK(Near(window.LastRect().Min.x, 100.0f) && Near(window.LastRect().Min.y, 150.0f));
    CHECK(Near(window.LastRect().Width(), 300.0f) && Near(window.LastRect().Height(), 200.0f));

    // A change of the property moves it (and only what changed: the other axis is not applied again).
    fixture.Model->X = 400.0f;
    fixture.Model->W = 250.0f;
    fixture.Frames(2);
    CHECK(Near(window.LastRect().Min.x, 400.0f) && Near(window.LastRect().Min.y, 150.0f));
    CHECK(Near(window.LastRect().Width(), 250.0f) && Near(window.LastRect().Height(), 200.0f));
    CHECK(fixture.Errors.empty());
}

void TheUserCanMoveAWindowBetweenTwoChangesOfItsBoundPosition()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kPlacedWindow);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    const Control_t &window = view->Root();

    // Drags the title bar by (+60, +40).
    const ImVec2 grab(window.LastRect().Min.x + 60.0f, window.LastRect().Min.y + ImGui::GetFrameHeight() * 0.5f);
    fixture.Move(grab);
    fixture.Button(ImGuiMouseButton_Left, true);
    fixture.Move(ImVec2(grab.x + 60.0f, grab.y + 40.0f));
    fixture.Button(ImGuiMouseButton_Left, false);
    fixture.Frames(3);
    CHECK(Near(window.LastRect().Min.x, 160.0f, 2.0f) && Near(window.LastRect().Min.y, 190.0f, 2.0f));

    // Nothing changed in the ViewModel: the window is not snapped back.
    fixture.Frames(5);
    CHECK(Near(window.LastRect().Min.x, 160.0f, 2.0f) && Near(window.LastRect().Min.y, 190.0f, 2.0f));

    // Y changes: Y is applied, X keeps what the user made of it.
    fixture.Model->Y = 300.0f;
    fixture.Frames(2);
    CHECK(Near(window.LastRect().Min.x, 160.0f, 2.0f) && Near(window.LastRect().Min.y, 300.0f));
}

void ABoundAxisWinsOverTheLiteralOnItsAxisOnly()
{
    Fixture_t fixture;
    View_t *view =
        Prepare(fixture, R"({"Type": "Window", "Title": "Mixed", "Position": [50, 60], "Size": [210, 120], "X": "{Binding X}", "Content": {"Type": "Text", "Text": "x"}})");
    if (view == nullptr)
        return;

    fixture.Frames(3);
    const Control_t &window = view->Root();
    CHECK(Near(window.LastRect().Min.x, 100.0f) && Near(window.LastRect().Min.y, 60.0f));
    CHECK(Near(window.LastRect().Width(), 210.0f) && Near(window.LastRect().Height(), 120.0f));
}

void AnUnavailableBindingPlacesNothingAndIsReportedOnce()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, R"({"Type": "Window", "Title": "Lost", "Position": [50, 60], "X": "{Binding Missing}", "Content": {"Type": "Text", "Text": "x"}})");
    if (view == nullptr)
        return;

    fixture.Frames(6);
    CHECK(Near(view->Root().LastRect().Min.x, 50.0f) && Near(view->Root().LastRect().Min.y, 60.0f));
    CHECK(fixture.Errors.size() == 1 && fixture.Count("/X: {Binding Missing}") == 1);
}

// ----- Grid ---------------------------------------------------------------------------------------------------------------------------------

const char *const kGrid = R"({
    "Type": "Window", "Title": "Grid", "Position": [10, 10], "Size": [610, 300], "Flags": ["NoCollapse", "NoScrollbar"],
    "Content": {"Type": "Grid", "Name": "G", "Columns": "100, 2*, *", "Children": [
        {"Type": "Fill", "Name": "a0"}, {"Type": "Fill", "Name": "a1"}, {"Type": "Fill", "Name": "a2"},
        {"Type": "Fill", "Name": "b0"}, {"Type": "Fill", "Name": "b1", "Visible": "{Binding ShowMore}"}, {"Type": "Fill", "Name": "b2"},
        {"Type": "Fill", "Name": "c0"}
    ]}
})";

void GridColumnsAreFixedProportionalAndTheCellsFlowByRow()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kGrid);
    if (view == nullptr)
        return;

    fixture.Frames(4);
    const float padding = ImGui::GetStyle().CellPadding.x;
    const Rect_t a0 = Find(*view, "a0")->LastRect(), a1 = Find(*view, "a1")->LastRect(), a2 = Find(*view, "a2")->LastRect();
    const Rect_t b0 = Find(*view, "b0")->LastRect(), b2 = Find(*view, "b2")->LastRect(), c0 = Find(*view, "c0")->LastRect();

    // The fixed column has the requested width (a cell has the cell padding on each side), the two others share what is left 2:1.
    CHECK(Near(a0.Width(), 100.0f));
    CHECK(Near(a1.Min.x - a0.Min.x, 100.0f + 2.0f * padding));
    CHECK(Near(a2.Min.x - a1.Min.x, a1.Width() + 2.0f * padding));
    CHECK(a2.Width() > 0.0f && a1.Width() / a2.Width() > 1.9f && a1.Width() / a2.Width() < 2.1f);

    // The grid fills the width of the window: the last column ends at the right edge of the content.
    CHECK(Near(a2.Max.x, view->Root().LastRect().Max.x - ImGui::GetStyle().WindowPadding.x, 2.0f));

    // The cells go row by row, in the same columns.
    CHECK(Near(b0.Min.x, a0.Min.x) && Near(b2.Min.x, a2.Min.x) && Near(c0.Min.x, a0.Min.x));
    CHECK(b0.Min.y > a0.Max.y && Near(b0.Min.y, a1.Max.y + 2.0f * ImGui::GetStyle().CellPadding.y, 2.0f));
    CHECK(c0.Min.y > b0.Max.y);

    // The control is the table: its rectangle holds the cells.
    const Rect_t grid = Find(*view, "G")->LastRect();
    CHECK(grid.Min.x <= a0.Min.x && grid.Max.x >= a2.Max.x && grid.Min.y <= a0.Min.y && grid.Max.y >= c0.Max.y);
}

void AnInvisibleGridChildKeepsItsCell()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kGrid);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    Control_t *b1 = Find(*view, "b1");
    CHECK(!IsDrawnNow(b1) && b1->LastRect().IsEmpty()); // ShowMore is false.

    // b2 is still in the third column and c0 still starts the third row.
    const float a2x = Find(*view, "a2")->LastRect().Min.x;
    CHECK(Near(Find(*view, "b2")->LastRect().Min.x, a2x));
    CHECK(Near(Find(*view, "c0")->LastRect().Min.x, Find(*view, "a0")->LastRect().Min.x));

    fixture.Model->ShowMore = true;
    fixture.Frames(2);
    CHECK(IsDrawnNow(b1) && Near(b1->LastRect().Min.x, Find(*view, "a1")->LastRect().Min.x));
}

void AnAutoColumnFitsItsWidestCell()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, R"({
        "Type": "Window", "Title": "Auto", "Position": [10, 10], "Size": [500, 200], "Flags": ["NoCollapse"],
        "Content": {"Type": "Grid", "Columns": "Auto, *", "Children": [
            {"Type": "Text", "Name": "short", "Text": "ab"}, {"Type": "Fill", "Name": "f0"},
            {"Type": "Text", "Name": "long", "Text": "a much longer label"}, {"Type": "Fill", "Name": "f1"}
        ]}
    })");
    if (view == nullptr)
        return;

    fixture.Frames(5);
    const float widest = ImGui::CalcTextSize("a much longer label").x;
    const float pitch  = Find(*view, "f0")->LastRect().Min.x - Find(*view, "short")->LastRect().Min.x;
    CHECK(Near(pitch, widest + 2.0f * ImGui::GetStyle().CellPadding.x, 1.5f));
    CHECK(Near(Find(*view, "f1")->LastRect().Min.x, Find(*view, "f0")->LastRect().Min.x));
}

void AGridRefusesMalformedColumns()
{
    for (const char *columns : {"100, abc", "", "100,,*", "-5", "0", "*x", "2**"})
    {
        Fixture_t fixture;
        const std::string json        = std::string(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Grid", "Columns": ")") + columns + R"(", "Children": []}})";
        const ViewLoadResult_t result = ViewLoader_t(fixture.Controls, &fixture.Converters).Load("Bad", json);
        const bool refused            = !result.Ok() && result.ErrorText().find("/Content/Columns") != std::string::npos;
        CHECK(refused);
        if (!refused)
            std::fprintf(stderr, "    columns \"%s\": %s\n", columns, result.ErrorText().c_str());
    }

    Fixture_t fixture;
    const ViewLoadResult_t missing = ViewLoader_t(fixture.Controls, &fixture.Converters).Load("Bad", R"({"Type": "Grid"})");
    CHECK(!missing.Ok() && HasError(missing.Errors, LoadErrorKind_e::MissingProperty, ""));
}

// ----- TabControl ---------------------------------------------------------------------------------------------------------------------------

const char *const kTabs = R"({
    "Type": "Window", "Title": "Tabs", "Position": [10, 10], "Size": [400, 300], "Flags": ["NoCollapse"],
    "Content": {"Type": "TabControl", "Name": "Tabs", "SelectedIndex": "{Binding Tab, Mode=TwoWay}", "Children": [
        {"Type": "TabItem", "Name": "i0", "Header": "One", "Content": {"Type": "Text", "Name": "t0", "Text": "first"}},
        {"Type": "TabItem", "Name": "i1", "Header": "Two", "Content": {"Type": "Text", "Name": "t1", "Text": "second"}},
        {"Type": "TabItem", "Name": "i2", "Header": "Three", "Content": {"Type": "Text", "Name": "t2", "Text": "third"}}
    ]}
})";

// Which of the three contents was drawn by the last frame.
std::string DrawnTabs(View_t &view)
{
    std::string drawn;
    for (const char *name : {"t0", "t1", "t2"})
    {
        if (IsDrawnNow(view.FindByName(name)))
            drawn += name;
    }
    return drawn;
}

void TheBoundTabIsSelectedAndFollowsTheUser()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kTabs);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    CHECK(DrawnTabs(*view) == "t0");

    // The ViewModel selects a tab: it takes a frame or two, and the property is not written back.
    fixture.Model->Tab = 2;
    fixture.Frames(4);
    CHECK(DrawnTabs(*view) == "t2");
    CHECK(fixture.Model->Tab == 2);

    // The user clicks the second tab: the property follows.
    Control_t *header = Find(*view, "i1");
    CHECK(!header->LastRect().IsEmpty());
    fixture.Click(header->LastRect().Center());
    CHECK(DrawnTabs(*view) == "t1");
    CHECK(fixture.Model->Tab == 1);

    // And the ViewModel can select again.
    fixture.Model->Tab = 0;
    fixture.Frames(4);
    CHECK(DrawnTabs(*view) == "t0" && fixture.Model->Tab == 0);
    CHECK(fixture.Errors.empty());
}

void ABoundTabIsSelectedFromTheFirstFrameAndASelectionCanBeAskedTwice()
{
    Fixture_t fixture;
    fixture.Model->Tab = 2;
    View_t *view       = Prepare(fixture, kTabs);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    CHECK(DrawnTabs(*view) == "t2" && fixture.Model->Tab == 2);

    // Two changes in a row, faster than ImGui applies them: the last one wins.
    fixture.Model->Tab = 0;
    fixture.Frame();
    fixture.Model->Tab = 1;
    fixture.Frames(4);
    CHECK(DrawnTabs(*view) == "t1" && fixture.Model->Tab == 1);
}

void ALiteralSelectedIndexOnlyChoosesTheFirstTab()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, R"({
        "Type": "Window", "Title": "Tabs", "Position": [10, 10], "Size": [400, 300],
        "Content": {"Type": "TabControl", "SelectedIndex": 1, "Children": [
            {"Type": "TabItem", "Name": "i0", "Header": "One", "Content": {"Type": "Text", "Name": "t0", "Text": "first"}},
            {"Type": "TabItem", "Name": "i1", "Header": "Two", "Content": {"Type": "Text", "Name": "t1", "Text": "second"}}
        ]}
    })");
    if (view == nullptr)
        return;

    fixture.Frames(4);
    CHECK(DrawnTabs(*view) == "t1");

    fixture.Click(Find(*view, "i0")->LastRect().Center());
    fixture.Frames(3);
    CHECK(DrawnTabs(*view) == "t0"); // Not pulled back to the literal.
}

void WithoutSelectedIndexTheUserDecides()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, R"({
        "Type": "Window", "Title": "Tabs", "Position": [10, 10], "Size": [400, 300],
        "Content": {"Type": "TabControl", "Children": [
            {"Type": "TabItem", "Name": "i0", "Header": "One", "Content": {"Type": "Text", "Name": "t0", "Text": "first"}},
            {"Type": "TabItem", "Name": "i1", "Header": "Two", "Content": {"Type": "Text", "Name": "t1", "Text": "second"}}
        ]}
    })");
    if (view == nullptr)
        return;

    fixture.Frames(3);
    CHECK(DrawnTabs(*view) == "t0");
    fixture.Click(Find(*view, "i1")->LastRect().Center());
    CHECK(DrawnTabs(*view) == "t1");
}

void ATabKeepsItsIdentityWhenItsHeaderChanges()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, R"({
        "Type": "Window", "Title": "Tabs", "Position": [10, 10], "Size": [400, 300],
        "Content": {"Type": "TabControl", "Children": [
            {"Type": "TabItem", "Name": "i0", "Header": "One", "Content": {"Type": "Text", "Name": "t0", "Text": "first"}},
            {"Type": "TabItem", "Name": "i1", "Header": "{Binding Title}", "Content": {"Type": "Text", "Name": "t1", "Text": "second"}}
        ]}
    })");
    if (view == nullptr)
        return;

    fixture.Frames(3);
    fixture.Click(Find(*view, "i1")->LastRect().Center());
    CHECK(DrawnTabs(*view) == "t1");

    fixture.Model->Title = "Another, much longer header";
    fixture.Frames(3);
    CHECK(DrawnTabs(*view) == "t1");
}

void AClosableTabWritesFalseToItsVisibleProperty()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, R"({
        "Type": "Window", "Title": "Tabs", "Position": [10, 10], "Size": [400, 300],
        "Content": {"Type": "TabControl", "Children": [
            {"Type": "TabItem", "Name": "i0", "Header": "One", "Content": {"Type": "Text", "Name": "t0", "Text": "first"}},
            {"Type": "TabItem", "Name": "i1", "Header": "Two", "Closable": true, "Visible": {"Binding": "ShowMore", "Mode": "TwoWay"},
             "Content": {"Type": "Text", "Name": "t1", "Text": "second"}}
        ]}
    })");
    if (view == nullptr)
        return;

    fixture.Model->ShowMore = true;
    fixture.Frames(3);
    const Rect_t header = Find(*view, "i1")->LastRect();
    CHECK(!header.IsEmpty());

    // The close button is at the right end of the tab.
    const float fontSize = ImGui::GetFontSize();
    fixture.Click(ImVec2(header.Max.x - ImGui::GetStyle().FramePadding.x - fontSize * 0.4f, header.Center().y));
    CHECK(!fixture.Model->ShowMore);
}

void TabControlAndTabItemRefuseTheWrongNeighbours()
{
    Fixture_t fixture;
    const ViewLoadResult_t wrongChild =
        ViewLoader_t(fixture.Controls, &fixture.Converters).Load("Bad", R"({"Type": "TabControl", "Children": [{"Type": "Text", "Text": "not a tab"}]})");
    CHECK(!wrongChild.Ok() && wrongChild.ErrorText().find("/Children/0") != std::string::npos && wrongChild.ErrorText().find("TabItem") != std::string::npos);

    // A TabItem outside a TabControl draws nothing and says so, once.
    View_t *view = Prepare(
        fixture,
        R"({"Type": "Window", "Title": "x", "Content": {"Type": "TabItem", "Name": "lost", "Header": "x", "Content": {"Type": "Text", "Name": "inner", "Text": "x"}}})");
    if (view == nullptr)
        return;

    fixture.Frames(5);
    CHECK(!IsDrawnNow(view->FindByName("inner")));
    CHECK(fixture.Errors.size() == 1 && fixture.Count("must be a child of a TabControl") == 1);
}

// ----- StackPanel ---------------------------------------------------------------------------------------------------------------------------

// A positive Spacing goes between two visible children only: an invisible child, in the middle or last, adds nothing. A last invisible child used
// to leave a SetCursorPos without an item, and ImGui asserted at EndGroup (a Group around the panel, as in a card, made no difference).
void AStackPanelSpacingSkipsItsInvisibleChildren()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, R"({
        "Type": "Window", "Title": "Spacing", "Position": [10, 10], "Size": [400, 300], "Flags": ["NoCollapse"],
        "Content": {"Type": "Group", "Content": {"Type": "StackPanel", "Spacing": 12, "Children": [
            {"Type": "Text", "Name": "a", "Text": "a"},
            {"Type": "Text", "Name": "hiddenMiddle", "Text": "hidden", "Visible": "{Binding ShowMore}"},
            {"Type": "Text", "Name": "hiddenMiddle2", "Text": "hidden", "Visible": "{Binding ShowMore}"},
            {"Type": "Text", "Name": "b", "Text": "b"},
            {"Type": "Text", "Name": "hiddenLast", "Text": "hidden", "Visible": "{Binding ShowEvenMore}"}
        ]}}
    })");
    if (view == nullptr)
        return;

    fixture.Frames(3);
    const Rect_t a = Find(*view, "a")->LastRect(), b = Find(*view, "b")->LastRect();
    CHECK(Near(b.Min.y, a.Max.y + 12.0f));
    CHECK(Find(*view, "hiddenMiddle")->LastRect().IsEmpty() && Find(*view, "hiddenLast")->LastRect().IsEmpty());

    // Shown, the children are spaced the same way.
    fixture.Model->ShowMore     = true;
    fixture.Model->ShowEvenMore = true;
    fixture.Frames(2);
    const Rect_t middle = Find(*view, "hiddenMiddle")->LastRect(), last = Find(*view, "hiddenLast")->LastRect();
    CHECK(Near(middle.Min.y, Find(*view, "a")->LastRect().Max.y + 12.0f));
    CHECK(Near(last.Min.y, Find(*view, "b")->LastRect().Max.y + 12.0f));

    // Hidden again: back to the first layout.
    fixture.Model->ShowMore     = false;
    fixture.Model->ShowEvenMore = false;
    fixture.Frames(2);
    CHECK(Near(Find(*view, "b")->LastRect().Min.y, Find(*view, "a")->LastRect().Max.y + 12.0f));
}

// ----- Group --------------------------------------------------------------------------------------------------------------------------------

void AGroupFramesItsContent()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, R"({
        "Type": "Window", "Title": "Group", "Position": [10, 10], "Size": [400, 300], "Flags": ["NoCollapse"],
        "Content": {"Type": "StackPanel", "Children": [
            {"Type": "Group", "Name": "G", "Header": "{Binding Title}", "Content": {"Type": "Text", "Name": "inner", "Text": "inside"}},
            {"Type": "Group", "Name": "Bare", "Content": {"Type": "Text", "Name": "bareInner", "Text": "inside"}},
            {"Type": "Text", "Name": "after", "Text": "after"}
        ]}
    })");
    if (view == nullptr)
        return;

    fixture.Frames(3);
    const Rect_t group = Find(*view, "G")->LastRect(), inner = Find(*view, "inner")->LastRect(), bare = Find(*view, "Bare")->LastRect();
    const Rect_t bareInner = Find(*view, "bareInner")->LastRect(), after = Find(*view, "after")->LastRect();

    // The content is inside the frame, with room around it, and below the title.
    CHECK(group.Min.x < inner.Min.x && group.Max.x > inner.Max.x && group.Max.y > inner.Max.y);
    CHECK(inner.Min.y >= group.Min.y + ImGui::GetTextLineHeight());
    // The frame is at least as wide as its title.
    CHECK(group.Width() >= ImGui::CalcTextSize("A title").x);
    CHECK(bare.Min.x < bareInner.Min.x && bare.Max.x > bareInner.Max.x && bare.Min.y < bareInner.Min.y && bare.Max.y > bareInner.Max.y);

    // The layout goes on below each group.
    CHECK(bare.Min.y >= group.Max.y && after.Min.y >= bare.Max.y);

    // The header follows its binding (a longer title makes a wider frame).
    fixture.Model->Title = "A very long title for a group of controls";
    fixture.Frames(2);
    CHECK(Find(*view, "G")->LastRect().Width() >= ImGui::CalcTextSize("A very long title for a group of controls").x);
}

void AGroupWidthIsAMinimumOrFillsTheWindow()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, R"({
        "Type": "Window", "Title": "Group", "Position": [10, 10], "Size": [400, 300], "Flags": ["NoCollapse", "NoScrollbar"],
        "Content": {"Type": "StackPanel", "Children": [
            {"Type": "Group", "Name": "Fixed", "Header": "h", "Width": 250, "Content": {"Type": "Text", "Text": "x"}},
            {"Type": "Group", "Name": "Fill", "Header": "h", "Width": -20, "Content": {"Type": "Text", "Text": "x"}},
            {"Type": "Group", "Name": "Small", "Header": "h", "Width": 5, "Content": {"Type": "Text", "Text": "a text wider than five pixels"}}
        ]}
    })");
    if (view == nullptr)
        return;

    fixture.Frames(3);
    CHECK(Near(Find(*view, "Fixed")->LastRect().Width(), 250.0f));

    const float available = view->Root().LastRect().Width() - 2.0f * ImGui::GetStyle().WindowPadding.x;
    CHECK(Near(Find(*view, "Fill")->LastRect().Width(), available - 20.0f, 2.0f));
    CHECK(Find(*view, "Small")->LastRect().Width() > ImGui::CalcTextSize("a text wider than five pixels").x);
}

// ----- ScrollViewer ---------------------------------------------------------------------------------------------------------------------------

const char *const kScroll = R"({
    "Type": "Window", "Title": "Scroll", "Position": [10, 10], "Size": [300, 400], "Flags": ["NoCollapse", "NoScrollbar", "NoScrollWithMouse"],
    "Content": {"Type": "ScrollViewer", "Name": "S", "Height": 100, "Width": 250, "Border": true, "StickToBottom": %STICK%, "Content": {"Type": "StackPanel", "Children": [
        {"Type": "Text", "Name": "t0", "Text": "line 0"}, {"Type": "Text", "Name": "t1", "Text": "line 1"}, {"Type": "Text", "Name": "t2", "Text": "line 2"},
        {"Type": "Text", "Name": "t3", "Text": "line 3"}, {"Type": "Text", "Name": "t4", "Text": "line 4"}, {"Type": "Text", "Name": "t5", "Text": "line 5"},
        {"Type": "Text", "Name": "t6", "Text": "line 6"}, {"Type": "Text", "Name": "t7", "Text": "line 7"},
        {"Type": "StackPanel", "Visible": "{Binding ShowMore}", "Children": [
            {"Type": "Text", "Text": "more 0"}, {"Type": "Text", "Text": "more 1"}, {"Type": "Text", "Text": "more 2"}, {"Type": "Text", "Text": "more 3"}, {"Type": "Text", "Text": "more 4"}]},
        {"Type": "StackPanel", "Visible": "{Binding ShowEvenMore}", "Children": [
            {"Type": "Text", "Text": "even more 0"}, {"Type": "Text", "Text": "even more 1"}, {"Type": "Text", "Text": "even more 2"}, {"Type": "Text", "Text": "even more 3"}]},
        {"Type": "ScrollProbe"}
    ]}}
})";

std::string ScrollView(bool stick)
{
    std::string json = kScroll;
    json.replace(json.find("%STICK%"), 7, stick ? "true" : "false");
    return json;
}

void AScrollViewerClipsItsContentAndTheWheelScrollsIt()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, ScrollView(false));
    if (view == nullptr)
        return;

    fixture.Model->ShowMore = true;
    fixture.Frames(4);
    const Rect_t region = Find(*view, "S")->LastRect();
    CHECK(Near(region.Width(), 250.0f) && Near(region.Height(), 100.0f));
    CHECK(g_ScrollMaxY > 0.0f && Near(g_ScrollY, 0.0f));

    // The first line is inside the region and the content goes on far below it.
    CHECK(Find(*view, "t0")->LastRect().Min.y >= region.Min.y && Find(*view, "t0")->LastRect().Max.y <= region.Max.y);
    CHECK(Find(*view, "t7")->LastRect().Min.y > region.Max.y);

    // The wheel, with the pointer over the region, scrolls it (and not the window: NoScrollWithMouse).
    fixture.Move(region.Center());
    ImGui::GetIO().AddMouseWheelEvent(0.0f, -2.0f);
    fixture.Frames(2);
    CHECK(g_ScrollY > 0.0f);
}

void AScrollViewerThatSticksToTheBottomFollowsTheContentUntilTheUserScrollsUp()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, ScrollView(true));
    if (view == nullptr)
        return;

    fixture.Frames(4);
    const Rect_t region = Find(*view, "S")->LastRect();
    CHECK(g_ScrollMaxY > 0.0f && Near(g_ScrollY, g_ScrollMaxY)); // Starts at the end.

    // The content grows: the view follows.
    fixture.Model->ShowMore = true;
    fixture.Frames(4);
    CHECK(g_ScrollMaxY > 0.0f && Near(g_ScrollY, g_ScrollMaxY));
    const float following = g_ScrollY;

    // The user scrolls up: the content grows, the view stays.
    fixture.Move(region.Center());
    ImGui::GetIO().AddMouseWheelEvent(0.0f, 2.0f);
    fixture.Frames(2);
    const float scrolledUp = g_ScrollY;
    CHECK(scrolledUp < following);
    fixture.Model->ShowEvenMore = true;
    fixture.Frames(4);
    CHECK(Near(g_ScrollY, scrolledUp) && g_ScrollY < g_ScrollMaxY - 1.0f);

    // Back at the bottom, the view follows again.
    ImGui::GetIO().AddMouseWheelEvent(0.0f, -20.0f);
    fixture.Frames(3);
    CHECK(Near(g_ScrollY, g_ScrollMaxY));
    fixture.Model->ShowMore = false;
    fixture.Frames(1);
    fixture.Model->ShowMore = true;
    fixture.Frames(4);
    CHECK(Near(g_ScrollY, g_ScrollMaxY));
}

// ----- Popup -------------------------------------------------------------------------------------------------------------------------------

const char *const kPopup = R"({
    "Type": "Window", "Title": "Popup", "Position": [10, 10], "Size": [300, 200], "Flags": ["NoCollapse"],
    "Content": {"Type": "StackPanel", "Children": [
        {"Type": "Text", "Name": "anchor", "Text": "anchor"},
        {"Type": "Popup", "Name": "P", "IsOpen": {"Binding": "PopupOpen", "Mode": "TwoWay"},
         "Content": {"Type": "Text", "Name": "inside", "Text": "inside the popup"}}
    ]}
})";

const ImVec2 kFarAway(1200.0f, 700.0f);

void APopupIsOpenedByItsPropertyAndClosedByAClickOutside()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kPopup);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    CHECK(!IsDrawnNow(view->FindByName("inside")) && Find(*view, "P")->LastRect().IsEmpty());

    fixture.Move(ImVec2(100.0f, 100.0f));
    fixture.Model->PopupOpen = true;
    fixture.Frames(3);
    CHECK(IsDrawnNow(view->FindByName("inside")) && !Find(*view, "P")->LastRect().IsEmpty());
    CHECK(fixture.Model->PopupOpen);

    // A click outside closes it, and the property says so.
    fixture.Click(kFarAway);
    CHECK(!fixture.Model->PopupOpen);
    CHECK(!IsDrawnNow(view->FindByName("inside")));

    // It opens again.
    fixture.Model->PopupOpen = true;
    fixture.Frames(3);
    CHECK(IsDrawnNow(view->FindByName("inside")));
    CHECK(fixture.Errors.empty());
}

void ThePropertyClosesAPopupAndReopensItRightAway()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kPopup);
    if (view == nullptr)
        return;

    fixture.Model->PopupOpen = true;
    fixture.Frames(3);
    CHECK(IsDrawnNow(view->FindByName("inside")));

    fixture.Model->PopupOpen = false;
    fixture.Frames(2);
    CHECK(!IsDrawnNow(view->FindByName("inside")) && !fixture.Model->PopupOpen);

    // Closed and opened again in two consecutive frames: a new opening, not a popup that ImGui closed behind the property's back.
    fixture.Model->PopupOpen = true;
    fixture.Frame();
    fixture.Model->PopupOpen = false;
    fixture.Frame();
    fixture.Model->PopupOpen = true;
    fixture.Frames(3);
    CHECK(IsDrawnNow(view->FindByName("inside")) && fixture.Model->PopupOpen);
}

const char *const kModal = R"({
    "Type": "Window", "Title": "Popup", "Position": [10, 10], "Size": [300, 200], "Flags": ["NoCollapse"],
    "Content": {"Type": "StackPanel", "Children": [
        {"Type": "Text", "Name": "anchor", "Text": "anchor"},
        {"Type": "Popup", "Name": "P", "Modal": true, "Title": "Confirm", "IsOpen": {"Binding": "ModalOpen", "Mode": "TwoWay"},
         "Content": {"Type": "Text", "Name": "inside", "Text": "Are you sure?"}}
    ]}
})";

void AModalPopupIsCenteredBlocksTheOutsideAndClosesWithItsButton()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kModal);
    if (view == nullptr)
        return;

    fixture.Model->ModalOpen = true;
    fixture.Frames(4);
    Control_t *popup = Find(*view, "P");
    CHECK(IsDrawnNow(view->FindByName("inside")));

    const ImVec2 center = popup->LastRect().Center();
    CHECK(Near(center.x, 640.0f, 3.0f) && Near(center.y, 360.0f, 3.0f));

    // A click outside does not close a modal popup.
    fixture.Click(kFarAway);
    CHECK(fixture.Model->ModalOpen && IsDrawnNow(view->FindByName("inside")));

    // Its close button does.
    const Rect_t rect       = popup->LastRect();
    const ImGuiStyle &style = ImGui::GetStyle();
    const float fontSize    = ImGui::GetFontSize();
    fixture.Click(ImVec2(rect.Max.x - style.FramePadding.x - fontSize * 0.5f, rect.Min.y + style.FramePadding.y + fontSize * 0.5f));
    CHECK(!fixture.Model->ModalOpen);
    CHECK(!IsDrawnNow(view->FindByName("inside")));
}

// ----- Titles that come from data ------------------------------------------------------------------------------------------------------------

// A title, a header or an entry with "##" is shown whole (Dear ImGui would cut it there): the '#' of "a##b" are counted in the glyphs of the frame.
void AWindowTitleWithDoubleHashIsShownWholeAndKeepsItsIdentity()
{
    Fixture_t fixture;
    View_t *view = Prepare(
        fixture,
        R"({"Type": "Window", "Name": "W", "Title": "{Binding Title}", "Position": [40, 30], "Size": [300, 200], "Flags": ["NoCollapse", "NoSavedSettings"],
            "Content": {"Type": "Text", "Text": "body"}})");
    if (view == nullptr)
        return;

    fixture.Model->Title = "a##b";
    fixture.Frames(3);
    CHECK(CountDrawnGlyphs('#') == 2);
    CHECK(IsDrawnNow(view->FindByName("W")));

    // The identity of the window is the view and the name, not the title: the other title is the same window (same place, one window).
    const Rect_t before  = view->Root().LastRect();
    fixture.Model->Title = "another title ### with more";
    fixture.Frames(3);
    CHECK(CountDrawnGlyphs('#') == 3);
    CHECK(Near(view->Root().LastRect().Min.x, before.Min.x) && Near(view->Root().LastRect().Min.y, before.Min.y));
    CHECK(Near(view->Root().LastRect().Width(), before.Width()));
    int windows = 0;
    for (ImGuiWindow *window : ImGui::GetCurrentContext()->Windows)
    {
        if (window->WasActive && std::string(window->Name).find("###Test/W") != std::string::npos)
            ++windows;
    }
    CHECK(windows == 1);
    CHECK(fixture.Errors.empty());
}

void ATabHeaderAndAModalTitleWithDoubleHashAreShownWhole()
{
    {
        Fixture_t fixture;
        View_t *view = Prepare(
            fixture,
            R"({"Type": "Window", "Title": "Tabs", "Position": [10, 10], "Size": [400, 300], "Flags": ["NoCollapse"],
                "Content": {"Type": "TabControl", "Name": "Tabs", "Children": [
                    {"Type": "TabItem", "Name": "i0", "Header": "a##b", "Content": {"Type": "Text", "Text": "first"}},
                    {"Type": "TabItem", "Name": "i1", "Header": "c##d", "Content": {"Type": "Text", "Text": "second"}}]}})");
        if (view == nullptr)
            return;
        fixture.Frames(4);
        CHECK(CountDrawnGlyphs('#') == 4);
        CHECK(fixture.Errors.empty());
    }

    {
        Fixture_t fixture;
        View_t *view = Prepare(
            fixture,
            R"({"Type": "Window", "Title": "Popup", "Position": [10, 10], "Size": [300, 200], "Flags": ["NoCollapse"],
                "Content": {"Type": "StackPanel", "Children": [
                    {"Type": "Text", "Text": "anchor"},
                    {"Type": "Popup", "Name": "P", "Modal": true, "Title": "{Binding Title}", "IsOpen": {"Binding": "ModalOpen", "Mode": "TwoWay"},
                     "Content": {"Type": "Text", "Name": "inside", "Text": "Are you sure?"}}]}})");
        if (view == nullptr)
            return;
        fixture.Model->Title     = "a##b";
        fixture.Model->ModalOpen = true;
        fixture.Frames(4);
        CHECK(IsDrawnNow(view->FindByName("inside")));
        CHECK(CountDrawnGlyphs('#') == 2);

        // A new title does not close the popup: its identity is "###popup".
        fixture.Model->Title = "c##d";
        fixture.Frames(3);
        CHECK(IsDrawnNow(view->FindByName("inside")) && fixture.Model->ModalOpen);
        CHECK(fixture.Errors.empty());
    }
}

// ----- ContextMenu -----------------------------------------------------------------------------------------------------------------------------

const char *const kMenu = R"({
    "Type": "Window", "Title": "Menu", "Position": [10, 10], "Size": [400, 300], "Flags": ["NoCollapse"],
    "Content": {"Type": "StackPanel", "Children": [
        {"Type": "ContextMenu", "Name": "Menu",
         "Content": {"Type": "Text", "Name": "target", "Text": "Bob"},
         "Menu": [
            {"Type": "MenuItem", "Name": "invite", "Header": "Invite", "Command": "{Binding Invite}", "CommandParameter": "bob", "Shortcut": "Ctrl+I"},
            {"Type": "MenuItem", "Name": "muted", "Header": "Muted", "Checked": {"Binding": "Muted", "Mode": "TwoWay"}},
            {"Type": "MenuItem", "Name": "locked", "Header": "Locked", "Command": "{Binding Locked}"}
         ]},
        {"Type": "ContextMenu", "Name": "ButtonMenu",
         "Content": {"Type": "Btn", "Name": "button", "Command": "{Binding Click}"},
         "Menu": [{"Type": "MenuItem", "Name": "other", "Header": "Other", "Command": "{Binding Invite}", "CommandParameter": "button"}]},
        {"Type": "Text", "Name": "elsewhere", "Text": "no menu here"}
    ]}
})";

bool IsMenuOpen(View_t &view, std::string_view item = "invite")
{
    return IsDrawnNow(view.FindByName(item));
}

void ARightClickOnTheTargetOpensTheMenuAndAnEntryRunsItsCommand()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kMenu);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    Control_t *menu   = Find(*view, "Menu");
    Control_t *target = Find(*view, "target");
    CHECK(!target->LastRect().IsEmpty() && Near(menu->LastRect().Min.x, target->LastRect().Min.x) && Near(menu->LastRect().Max.y, target->LastRect().Max.y));
    CHECK(!IsMenuOpen(*view));

    // A left click, or a right click elsewhere, opens nothing.
    fixture.Click(target->LastRect().Center(), ImGuiMouseButton_Left);
    CHECK(!IsMenuOpen(*view));
    fixture.Click(Find(*view, "elsewhere")->LastRect().Center(), ImGuiMouseButton_Right);
    CHECK(!IsMenuOpen(*view));

    // A right click on the target does, at the mouse.
    fixture.Click(target->LastRect().Center(), ImGuiMouseButton_Right);
    CHECK(IsMenuOpen(*view));
    Control_t *invite = Find(*view, "invite");
    CHECK(!invite->LastRect().IsEmpty() && invite->LastRect().Min.x >= target->LastRect().Center().x - 2.0f);
    CHECK(fixture.Model->Invited == 0);

    // Clicking an entry runs its command with its parameter, and closes the menu.
    fixture.Click(invite->LastRect().Center());
    CHECK(fixture.Model->Invited == 1 && fixture.Model->LastParameter == "bob");
    CHECK(!IsMenuOpen(*view));
    CHECK(fixture.Errors.empty());
}

void AnEntryRunsItsCommandAfterTheViewWasDrawn()
{
    Fixture_t fixture;
    CHECK(fixture.Controls.Register<Probe_t>("Probe"));
    View_t *view = Prepare(
        fixture,
        R"({"Type": "Window", "Title": "Menu", "Position": [10, 10], "Size": [400, 300], "Flags": ["NoCollapse"],
            "Content": {"Type": "StackPanel", "Children": [
                {"Type": "ContextMenu", "Name": "Menu", "Content": {"Type": "Text", "Name": "target", "Text": "Bob"},
                 "Menu": [{"Type": "MenuItem", "Name": "invite", "Header": "Invite", "Command": "{Binding Invite}", "CommandParameter": "bob"}]},
                {"Type": "Probe"}]}})");
    if (view == nullptr)
        return;

    g_ProbeSource = [&]() -> int64_t { return fixture.Model->Invited; };
    fixture.Frames(3);
    fixture.Click(Find(*view, "target")->LastRect().Center(), ImGuiMouseButton_Right);
    CHECK(IsMenuOpen(*view));

    fixture.Move(Find(*view, "invite")->LastRect().Center());
    fixture.Button(ImGuiMouseButton_Left, true);
    CHECK(fixture.Model->Invited == 0);

    // The frame of the click: the entry runs its command when the view is drawn, and the probe, drawn after it, did not see the effect.
    fixture.Button(ImGuiMouseButton_Left, false);
    CHECK(fixture.Model->Invited == 1 && fixture.Model->LastParameter == "bob");
    CHECK(g_ProbeSeen == 0);
    fixture.Frame();
    CHECK(g_ProbeSeen == 1);
    CHECK(fixture.Errors.empty());
    g_ProbeSource = nullptr;
}

void AnEntryWithDoubleHashInItsHeaderIsShownWhole()
{
    Fixture_t fixture;
    View_t *view = Prepare(
        fixture,
        R"({"Type": "Window", "Title": "Menu", "Position": [10, 10], "Size": [400, 300], "Flags": ["NoCollapse"],
            "Content": {"Type": "ContextMenu", "Name": "Menu", "Content": {"Type": "Text", "Name": "target", "Text": "Bob"},
             "Menu": [{"Type": "MenuItem", "Name": "entry", "Header": "{Binding Title}", "Command": "{Binding Invite}", "Shortcut": "Ctrl+I"}]}})");
    if (view == nullptr)
        return;

    fixture.Model->Title = "Bob ## Alice";
    fixture.Frames(3);
    fixture.Click(Find(*view, "target")->LastRect().Center(), ImGuiMouseButton_Right);
    CHECK(IsMenuOpen(*view, "entry"));
    CHECK(CountDrawnGlyphs('#') == 2);

    // The entry is still the same one when its text changes, and it works.
    fixture.Model->Title = "Carol";
    fixture.Frames(2);
    CHECK(IsMenuOpen(*view, "entry") && CountDrawnGlyphs('#') == 0);
    fixture.Click(Find(*view, "entry")->LastRect().Center());
    CHECK(fixture.Model->Invited == 1);
    CHECK(fixture.Errors.empty());
}

void ACheckedEntryTogglesItsTwoWayProperty()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kMenu);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    for (const bool expected : {true, false})
    {
        fixture.Click(Find(*view, "target")->LastRect().Center(), ImGuiMouseButton_Right);
        CHECK(IsMenuOpen(*view, "muted"));
        fixture.Click(Find(*view, "muted")->LastRect().Center());
        CHECK(fixture.Model->Muted == expected);
    }
}

void AnEntryWhoseCommandCannotRunIsDisabled()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kMenu);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    fixture.Click(Find(*view, "target")->LastRect().Center(), ImGuiMouseButton_Right);
    CHECK(IsMenuOpen(*view, "locked"));
    fixture.Click(Find(*view, "locked")->LastRect().Center());
    CHECK(fixture.Model->LockedRuns == 0);
    CHECK(IsMenuOpen(*view, "locked")); // A disabled entry does not close the menu.
    CHECK(fixture.Errors.empty());
}

void TheMenuOpensOverAnInteractiveTargetWithoutPressingIt()
{
    Fixture_t fixture;
    View_t *view = Prepare(fixture, kMenu);
    if (view == nullptr)
        return;

    fixture.Frames(3);
    fixture.Click(Find(*view, "button")->LastRect().Center(), ImGuiMouseButton_Right);
    CHECK(IsMenuOpen(*view, "other"));
    CHECK(fixture.Model->Clicks == 0);

    // The button still works with the left button, and the other menu was replaced by this one.
    fixture.Click(kFarAway);
    CHECK(!IsMenuOpen(*view, "other"));
    fixture.Click(Find(*view, "button")->LastRect().Center());
    CHECK(fixture.Model->Clicks == 1);
    CHECK(fixture.Errors.empty());
}

void AnInvisibleTargetDrawsNoMenuAndAContextMenuNeedsItsContent()
{
    Fixture_t fixture;
    View_t *view = Prepare(
        fixture,
        R"({"Type": "Window", "Title": "x", "Content": {"Type": "ContextMenu", "Name": "M", "Content": {"Type": "Text", "Name": "t", "Text": "x", "Visible": "{Binding ShowMore}"},
        "Menu": [{"Type": "MenuItem", "Name": "entry", "Header": "Entry"}]}})");
    if (view == nullptr)
        return;

    fixture.Frames(3);
    CHECK(!IsDrawnNow(view->FindByName("t")));
    fixture.Click(ImVec2(60.0f, 60.0f), ImGuiMouseButton_Right);
    CHECK(!IsMenuOpen(*view, "entry"));

    const ViewLoadResult_t missing = ViewLoader_t(fixture.Controls, &fixture.Converters).Load("Bad", R"({"Type": "ContextMenu", "Menu": []})");
    CHECK(!missing.Ok() && HasError(missing.Errors, LoadErrorKind_e::MissingProperty, ""));
}

// ----- Description ----------------------------------------------------------------------------------------------------------------------

void TheNewControlsAreDescribedForTheTools()
{
    Fixture_t fixture;
    const std::string description = fixture.Controls.Describe();
    for (const char *type : {"Grid", "TabControl", "TabItem", "Group", "ScrollViewer", "Popup", "ContextMenu", "MenuItem"})
    {
        const bool found = description.find(std::string("\"Type\":\"") + type + "\"") != std::string::npos;
        CHECK(found);
    }
    CHECK(description.find("\"Name\":\"Columns\"") != std::string::npos);
    CHECK(description.find("\"Name\":\"SelectedIndex\"") != std::string::npos);
}

const TestCase_t g_Tests[] = {
    TEST_CASE(AWindowFollowsItsBoundPositionAndSize),
    TEST_CASE(TheUserCanMoveAWindowBetweenTwoChangesOfItsBoundPosition),
    TEST_CASE(ABoundAxisWinsOverTheLiteralOnItsAxisOnly),
    TEST_CASE(AnUnavailableBindingPlacesNothingAndIsReportedOnce),
    TEST_CASE(GridColumnsAreFixedProportionalAndTheCellsFlowByRow),
    TEST_CASE(AnInvisibleGridChildKeepsItsCell),
    TEST_CASE(AnAutoColumnFitsItsWidestCell),
    TEST_CASE(AGridRefusesMalformedColumns),
    TEST_CASE(TheBoundTabIsSelectedAndFollowsTheUser),
    TEST_CASE(ABoundTabIsSelectedFromTheFirstFrameAndASelectionCanBeAskedTwice),
    TEST_CASE(ALiteralSelectedIndexOnlyChoosesTheFirstTab),
    TEST_CASE(WithoutSelectedIndexTheUserDecides),
    TEST_CASE(ATabKeepsItsIdentityWhenItsHeaderChanges),
    TEST_CASE(AClosableTabWritesFalseToItsVisibleProperty),
    TEST_CASE(TabControlAndTabItemRefuseTheWrongNeighbours),
    TEST_CASE(AStackPanelSpacingSkipsItsInvisibleChildren),
    TEST_CASE(AGroupFramesItsContent),
    TEST_CASE(AGroupWidthIsAMinimumOrFillsTheWindow),
    TEST_CASE(AScrollViewerClipsItsContentAndTheWheelScrollsIt),
    TEST_CASE(AScrollViewerThatSticksToTheBottomFollowsTheContentUntilTheUserScrollsUp),
    TEST_CASE(APopupIsOpenedByItsPropertyAndClosedByAClickOutside),
    TEST_CASE(ThePropertyClosesAPopupAndReopensItRightAway),
    TEST_CASE(AModalPopupIsCenteredBlocksTheOutsideAndClosesWithItsButton),
    TEST_CASE(ARightClickOnTheTargetOpensTheMenuAndAnEntryRunsItsCommand),
    TEST_CASE(AnEntryRunsItsCommandAfterTheViewWasDrawn),
    TEST_CASE(AnEntryWithDoubleHashInItsHeaderIsShownWhole),
    TEST_CASE(AWindowTitleWithDoubleHashIsShownWholeAndKeepsItsIdentity),
    TEST_CASE(ATabHeaderAndAModalTitleWithDoubleHashAreShownWhole),
    TEST_CASE(ACheckedEntryTogglesItsTwoWayProperty),
    TEST_CASE(AnEntryWhoseCommandCannotRunIsDisabled),
    TEST_CASE(TheMenuOpensOverAnInteractiveTargetWithoutPressingIt),
    TEST_CASE(AnInvisibleTargetDrawsNoMenuAndAContextMenuNeedsItsContent),
    TEST_CASE(TheNewControlsAreDescribedForTheTools),
};

} // namespace

int main()
{
    return RunTests("layout_popups_test", g_Tests);
}
