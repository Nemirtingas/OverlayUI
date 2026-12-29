#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include <cmath>
#include <initializer_list>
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

struct Profile_t : ViewModel_t
{
    Profile_t() { Property("Name", &Name); }

    std::string Name = "Bob";
};

struct Main_t : ViewModel_t
{
    Main_t()
    {
        Property("IsOpen", &IsOpen);
        Property("Summary", &Summary);
        Property("ShowDetails", &ShowDetails);
        Child("Profile", &Profile);
    }

    bool IsOpen         = true;
    std::string Summary = "3 of 10";
    bool ShowDetails    = true;
    Profile_t Profile;
};

// ----- Host controls -------------------------------------------------------------------------------------------------------------------

int g_LiveProbes = 0;
std::vector<ImGuiID> g_ProbeIds;

// A button with a bindable label: records its ImGui identifier.
class Probe_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Probe_t> &type) { type.Property("Label", &Probe_t::_Label).Required(); }

    Probe_t() { ++g_LiveProbes; }
    ~Probe_t() override { --g_LiveProbes; }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        ImGui::Button(_Label.Get(context.Binding()).c_str());
        g_ProbeIds.push_back(ImGui::GetItemID());
    }

  private:
    Bound_t<std::string> _Label;
};

bool g_Throw = true;

// Draws half of something, then throws: the ImGui stacks must be restored by the library.
class Thrower_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Thrower_t> &) {}

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        ImGui::BeginGroup();
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 0, 0, 255));
        ImGui::PushID("unbalanced");
        ImGui::TextUnformatted("before the exception");
        if (g_Throw)
            throw std::runtime_error("the host's drawing failed");
        ImGui::PopID();
        ImGui::PopStyleColor();
        ImGui::EndGroup();
    }
};

struct Fixture_t : QueueFixture_t
{
    Fixture_t()
    {
        CHECK(Controls.Register<Probe_t>("Probe"));
        CHECK(Controls.Register<Thrower_t>("Thrower"));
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

    // One ImGui frame that draws `views` with the model as data context.
    void Frame(std::initializer_list<View_t *> views)
    {
        Context.RunFrame(
            [&]()
            {
                for (View_t *view : views)
                    view->Draw(Value_t::FromViewModel(Model.get()), &Registry);
            });
    }

    // Moves the mouse to `point`, presses and releases the left button, one frame each.
    void Click(ImVec2 point, std::initializer_list<View_t *> views)
    {
        ImGuiIO &io = ImGui::GetIO();
        io.AddMousePosEvent(point.x, point.y);
        Frame(views);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Frame(views);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        Frame(views);
    }

    ControlRegistry_t Controls;
    ConverterRegistry_t Converters;
    ViewModelRegistry_t Registry;
    std::shared_ptr<Main_t> Model = std::make_shared<Main_t>();
    ImGuiTestContext_t Context;
};

const char *const kMainView = R"({
    "Type": "Window", "Name": "Main", "Title": "{Binding Summary}", "Visible": {"Binding": "IsOpen", "Mode": "TwoWay"},
    "Size": [400, 300], "Position": [50, 60], "Flags": ["NoCollapse"],
    "Content": {"Type": "StackPanel", "Name": "Panel", "Children": [
        {"Type": "Text", "Name": "Summary", "Text": "{Binding Summary}"},
        {"Type": "StackPanel", "Name": "Row", "Orientation": "Horizontal", "DataContext": "{Binding Profile}", "Children": [
            {"Type": "Text", "Name": "ProfileName", "Text": "{Binding Name}"},
            {"Type": "Text", "Name": "RootSummary", "Text": "{Binding Summary, Source=Root}"},
            {"Type": "Text", "Name": "ParentSummary", "Text": "{Binding Summary, Source=Parent}"}
        ]},
        {"Type": "Text", "Name": "Details", "Visible": "{Binding ShowDetails}", "Text": "details"}
    ]}
})";

float TextWidth(const std::string &text)
{
    return ImGui::CalcTextSize(text.c_str()).x;
}

bool Near(float a, float b)
{
    return std::fabs(a - b) < 0.5f;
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

// ----- Tests -----------------------------------------------------------------------------------------------------------------------------

void ABoundViewShowsAndFollowsItsViewModel()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Test", kMainView);
    if (view == nullptr)
        return;

    fixture.Frame({view.get()});

    // The window: position and size of the document.
    const Control_t &window = view->Root();
    CHECK(window.LastRect().Min.x == 50.0f && window.LastRect().Min.y == 60.0f);
    CHECK(window.LastRect().Width() == 400.0f && window.LastRect().Height() == 300.0f);
    CHECK(window.LastDrawnFrame() == ImGui::GetFrameCount());

    // The text shows the bound value: its item is exactly as wide as that text.
    const Control_t *summary = view->FindByName("Summary");
    CHECK(summary != nullptr && Near(summary->LastRect().Width(), TextWidth("3 of 10")));
    CHECK(window.LastRect().Contains(summary->LastRect().Min));

    // ...and follows it on the next frame.
    fixture.Model->Summary = "a much longer summary than before";
    fixture.Frame({view.get()});
    CHECK(Near(summary->LastRect().Width(), TextWidth("a much longer summary than before")));

    // DataContext: the row reads the Profile; Root and Parent still reach the model.
    const Control_t *name   = view->FindByName("ProfileName");
    const Control_t *root   = view->FindByName("RootSummary");
    const Control_t *parent = view->FindByName("ParentSummary");
    CHECK(Near(name->LastRect().Width(), TextWidth("Bob")));
    CHECK(Near(root->LastRect().Width(), TextWidth(fixture.Model->Summary)));
    CHECK(Near(parent->LastRect().Width(), TextWidth(fixture.Model->Summary)));
    fixture.Model->Profile.Name = "Alice";
    fixture.Frame({view.get()});
    CHECK(Near(name->LastRect().Width(), TextWidth("Alice")));

    // Horizontal: same line, left to right. Vertical: one below the other.
    CHECK(root->LastRect().Min.y == name->LastRect().Min.y && root->LastRect().Min.x > name->LastRect().Max.x);
    CHECK(parent->LastRect().Min.x > root->LastRect().Max.x);
    const Control_t *row     = view->FindByName("Row");
    const Control_t *details = view->FindByName("Details");
    CHECK(row->LastRect().Min.y > summary->LastRect().Max.y);
    CHECK(details->LastRect().Min.y > row->LastRect().Max.y);
    // A panel's rectangle is its group: it covers its children.
    CHECK(row->LastRect().Min.x <= name->LastRect().Min.x && row->LastRect().Max.x >= parent->LastRect().Max.x);

    // The snapshot: the tree and the values as they would be drawn.
    const ControlSnapshot_t snapshot = view->Snapshot(Value_t::FromViewModel(fixture.Model.get()), &fixture.Registry);
    CHECK(snapshot.Type == "Window" && snapshot.Name == "Main" && snapshot.Origin.empty() && snapshot.Children.size() == 1);
    const PropertySnapshot_t *title = FindProperty(snapshot, "Title");
    CHECK(title != nullptr && title->IsBound && title->Binding == "{Binding Summary}" && title->Value == Value_t(fixture.Model->Summary));
    const PropertySnapshot_t *flags = FindProperty(snapshot, "Flags");
    CHECK(flags != nullptr && flags->Value == Value_t("NoCollapse") && !flags->IsBound);
    CHECK(FindProperty(snapshot, "Size")->Value == Value_t("[400, 300]"));
    const ControlSnapshot_t &rowSnapshot = snapshot.Children[0].Children[1];
    CHECK(rowSnapshot.Name == "Row" && rowSnapshot.Origin == "/Content/Children/1" && rowSnapshot.Children.size() == 3);
    CHECK(FindProperty(rowSnapshot.Children[0], "Text")->Value == Value_t("Alice"));
    CHECK(FindProperty(rowSnapshot.Children[0], "Text")->Status == BoundStatus_e::Ok);
    CHECK(rowSnapshot.Children[0].LastDrawnFrame == ImGui::GetFrameCount());
    CHECK(rowSnapshot.Children[0].LastRect.Min.x == name->LastRect().Min.x);

    CHECK(fixture.Errors.empty());
    for (const std::string &error : fixture.Errors)
        std::fprintf(stderr, "    %s\n", error.c_str());
}

void AnInvisibleControlIsNotDrawn()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Test", kMainView);
    if (view == nullptr)
        return;

    fixture.Frame({view.get()});
    const Control_t *details = view->FindByName("Details");
    CHECK(!details->LastRect().IsEmpty());

    fixture.Model->ShowDetails = false;
    fixture.Frame({view.get()});
    CHECK(details->LastRect().IsEmpty() && details->LastDrawnFrame() == -1);

    fixture.Model->ShowDetails = true;
    fixture.Frame({view.get()});
    CHECK(!details->LastRect().IsEmpty() && details->LastDrawnFrame() == ImGui::GetFrameCount());
}

void ClosingTheWindowWritesFalseToTheBoundProperty()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Test", kMainView);
    if (view == nullptr)
        return;

    fixture.Frame({view.get()});
    const Rect_t rect        = view->Root().LastRect();
    const ImGuiStyle &style  = ImGui::GetStyle();
    const float fontSize     = ImGui::GetFontSize();
    const ImVec2 closeButton = ImVec2(rect.Max.x - style.FramePadding.x - fontSize * 0.5f, rect.Min.y + style.FramePadding.y + fontSize * 0.5f);

    fixture.Click(closeButton, {view.get()});
    CHECK(!fixture.Model->IsOpen);

    // Not drawn any more.
    fixture.Frame({view.get()});
    CHECK(view->Root().LastRect().IsEmpty());

    // The ViewModel opens it again.
    fixture.Model->IsOpen = true;
    fixture.Frame({view.get()});
    CHECK(!view->Root().LastRect().IsEmpty());
    CHECK(fixture.Errors.empty());
}

void AClosedWindowWithALiteralVisibleStaysClosedAcrossAReplacement()
{
    Fixture_t fixture;
    const char *const json       = R"({"Type": "Window", "Name": "Tool", "Title": "Tool", "Position": [10, 10], "Size": [200, 100], "Content": {"Type": "Text", "Text": "x"}})";
    std::unique_ptr<View_t> view = fixture.Load("Tool", json);
    if (view == nullptr)
        return;

    fixture.Frame({view.get()});
    const Rect_t rect = view->Root().LastRect();
    fixture.Click(
        ImVec2(rect.Max.x - ImGui::GetStyle().FramePadding.x - ImGui::GetFontSize() * 0.5f, rect.Min.y + ImGui::GetStyle().FramePadding.y + ImGui::GetFontSize() * 0.5f),
        {view.get()});
    fixture.Frame({view.get()});
    CHECK(view->Root().LastRect().IsEmpty());

    // The state names the window; a new view of the same document (a replacement) gets it back.
    const ViewState_t state = view->SaveState();
    CHECK(state.size() == 1 && state.count("Tool") == 1 && *state.at("Tool").Find("Visible") == Value_t(false));

    std::unique_ptr<View_t> replacement = fixture.Load("Tool", json);
    replacement->RestoreState(state);
    view.reset();
    fixture.Frame({replacement.get()});
    CHECK(replacement->Root().LastRect().IsEmpty());

    // Without the state it is open.
    std::unique_ptr<View_t> fresh = fixture.Load("Tool", json);
    fixture.Frame({fresh.get()});
    CHECK(!fresh->Root().LastRect().IsEmpty());
}

void ControlsWithTheSameLabelDoNotShareAnIdentifier()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Ids", R"({"Type": "Window", "Title": "Ids", "Content": {"Type": "StackPanel", "Children": [
        {"Type": "Probe", "Label": "OK"},
        {"Type": "Probe", "Label": "OK"},
        {"Type": "StackPanel", "Children": [{"Type": "Probe", "Label": "OK"}]},
        {"Type": "Probe", "Name": "First", "Label": "OK"},
        {"Type": "Probe", "Name": "Second", "Label": "OK"}
    ]}})");
    if (view == nullptr)
        return;

    g_ProbeIds.clear();
    fixture.Frame({view.get()});
    CHECK(g_ProbeIds.size() == 5);
    for (size_t i = 0; i < g_ProbeIds.size(); ++i)
    {
        for (size_t j = i + 1; j < g_ProbeIds.size(); ++j)
            CHECK(g_ProbeIds[i] != g_ProbeIds[j]);
    }

    // The identifiers are stable from frame to frame (the state ImGui keeps for a widget follows it).
    const std::vector<ImGuiID> first = g_ProbeIds;
    g_ProbeIds.clear();
    fixture.Frame({view.get()});
    CHECK(g_ProbeIds == first);

    // Two views with windows of the same title (and no Name) are two windows.
    std::unique_ptr<View_t> a = fixture.Load("A", R"({"Type": "Window", "Title": "Same", "Position": [0, 0], "Size": [100, 100]})");
    std::unique_ptr<View_t> b = fixture.Load("B", R"({"Type": "Window", "Title": "Same", "Position": [300, 300], "Size": [100, 100]})");
    fixture.Frame({a.get(), b.get()});
    CHECK(a->Root().LastRect().Min.x == 0.0f && b->Root().LastRect().Min.x == 300.0f);

    // The title can change: the window keeps its identity (and its position).
    std::unique_ptr<View_t> titled = fixture.Load("Titled", R"({"Type": "Window", "Name": "W", "Title": "{Binding Summary}", "Position": [500, 20], "Size": [100, 100]})");
    fixture.Frame({titled.get()});
    fixture.Context.RunFrame(
        [&]()
        {
            ImGui::SetWindowPos("3 of 10###Titled/W", ImVec2(510.0f, 30.0f)); // The user moves it.
            titled->Draw(Value_t::FromViewModel(fixture.Model.get()), &fixture.Registry);
        });
    fixture.Model->Summary = "renamed";
    fixture.Frame({titled.get()});
    CHECK(titled->Root().LastRect().Min.x == 510.0f && titled->Root().LastRect().Min.y == 30.0f);
}

void HostControlsAreCreatedAndDestroyed()
{
    Fixture_t fixture;
    {
        std::unique_ptr<View_t> view =
            fixture.Load("Probes", R"({"Type": "StackPanel", "Children": [{"Type": "Probe", "Label": "a"}, {"Type": "Probe", "Label": "{Binding Summary}"}]})");
        CHECK(g_LiveProbes == 2);
        g_ProbeIds.clear();
        fixture.Frame({view.get()});
        CHECK(g_ProbeIds.size() == 2);
    }
    CHECK(g_LiveProbes == 0);
}

void AnExceptionWhileDrawingIsReportedOnceAndTheFrameSurvives()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Throw", R"({"Type": "Window", "Title": "Throw", "Content": {"Type": "StackPanel", "Children": [
        {"Type": "Thrower", "Name": "Bad"},
        {"Type": "Text", "Name": "After", "Text": "drawn after the failure"}
    ]}})");
    if (view == nullptr)
        return;

    g_Throw = true;
    for (int frame = 0; frame < 5; ++frame)
        fixture.Frame({view.get()}); // ImGui would assert at the end of the frame on an unbalanced stack.

    CHECK(fixture.Count("the host's drawing failed") == 1);
    CHECK(fixture.Count("/Content/Children/0 (Thrower)") == 1);
    // The rest of the view is drawn.
    CHECK(!view->FindByName("After")->LastRect().IsEmpty());

    // Recovered, then failing again: reported again.
    g_Throw = false;
    fixture.Frame({view.get()});
    g_Throw = true;
    fixture.Frame({view.get()});
    fixture.Frame({view.get()});
    CHECK(fixture.Count("the host's drawing failed") == 2);
    g_Throw = true;
}

void AViewNamesItsDataContextByItself()
{
    Fixture_t fixture;
    // The host gives no data context: the root picks its ViewModel in the registry, and it becomes the Root of the view.
    std::unique_ptr<View_t> view = fixture.Load("ByName", R"({"Type": "Window", "Title": "x", "DataContext": "{Binding ViewModel=Main}", "Content": {"Type": "StackPanel",
        "DataContext": "{Binding Profile}", "Children": [{"Type": "Text", "Name": "Name", "Text": "{Binding Name}"}, {"Type": "Text", "Name": "Root", "Text": "{Binding Summary, Source=Root}"}]}})");
    if (view == nullptr)
        return;

    fixture.Context.RunFrame([&]() { view->Draw(Value_t(), &fixture.Registry); });
    CHECK(Near(view->FindByName("Name")->LastRect().Width(), TextWidth("Bob")));
    CHECK(Near(view->FindByName("Root")->LastRect().Width(), TextWidth("3 of 10")));
    CHECK(fixture.Errors.empty());
}

void BindingErrorsAreReportedOnceWithTheirPointer()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load("Errors", R"({"Type": "Window", "Title": "x", "Content": {"Type": "Text", "Text": "{Binding Missing}"}})");
    if (view == nullptr)
        return;

    for (int frame = 0; frame < 10; ++frame)
        fixture.Frame({view.get()});
    CHECK(fixture.Errors.size() == 1 && fixture.Count("/Content/Text: {Binding Missing}") == 1);
}

const TestCase_t g_Tests[] = {
    TEST_CASE(ABoundViewShowsAndFollowsItsViewModel),
    TEST_CASE(AnInvisibleControlIsNotDrawn),
    TEST_CASE(ClosingTheWindowWritesFalseToTheBoundProperty),
    TEST_CASE(AClosedWindowWithALiteralVisibleStaysClosedAcrossAReplacement),
    TEST_CASE(ControlsWithTheSameLabelDoNotShareAnIdentifier),
    TEST_CASE(HostControlsAreCreatedAndDestroyed),
    TEST_CASE(AnExceptionWhileDrawingIsReportedOnceAndTheFrameSurvives),
    TEST_CASE(AViewNamesItsDataContextByItself),
    TEST_CASE(BindingErrorsAreReportedOnceWithTheirPointer),
};

} // namespace

int main()
{
    return RunTests("controls_core_test", g_Tests);
}
