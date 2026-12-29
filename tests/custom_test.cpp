#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include <OverlayUi/CustomRenderer.h>

#include OVERLAYUI_IMGUI_INTERNAL_HEADER

#include <cmath>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// The Custom control: the registry of draw functions, the free properties of a node, the errors of loading, an exception thrown by the host's
// drawing, and the free properties as a feature of the core for a control type of the host.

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
        Property("Fps", &Fps);
        Property("Selected", &Selected);
        Property("Computed", [this]() { return Fps * 2.0; });
        List("Samples", &Samples);
        Child("Profile", &Profile);
    }

    double Fps                  = 60.0;
    int Selected                = 0;
    std::vector<double> Samples = {1.0, 2.5, 4.0};
    Profile_t Profile;
};

// ----- What a draw function saw ---------------------------------------------------------------------------------------------------------

struct Seen_t
{
    int Calls               = 0;
    const ViewModel_t *Self = nullptr;
    const ViewModel_t *Root = nullptr;
    std::string Renderer;
    std::string ControlName;
    std::string Origin;
    std::string ViewId;

    bool HasColor   = false;
    bool HasMissing = true;
    std::string Color;
    int64_t Count                     = -1;
    double Fps                        = -1.0;
    bool Flag                         = false;
    size_t Samples                    = 0;
    double LastSample                 = 0.0;
    BoundSetStatus_e SetStatus        = BoundSetStatus_e::Failed;
    BoundSetStatus_e LiteralSetStatus = BoundSetStatus_e::Failed;
    BoundSetStatus_e OneWaySetStatus  = BoundSetStatus_e::Failed;
};

bool g_Throw = true;

// ----- The fixture ---------------------------------------------------------------------------------------------------------------------

struct Fixture_t : QueueFixture_t
{
    Fixture_t()
    {
        // Reads everything a node can give.
        CHECK(Renderers.Register(
            "Probe",
            [this](const CustomDrawContext_t &draw)
            {
                ++Probe.Calls;
                Probe.Self        = draw.DataContext().AsViewModel();
                Probe.Root        = draw.Binding().Root.AsViewModel();
                Probe.Renderer    = draw.Renderer();
                Probe.ControlName = draw.Control().Name();
                Probe.Origin      = draw.Control().Origin();
                Probe.ViewId      = std::string(draw.Context().ViewId());

                Probe.HasColor   = draw.Has("Color");
                Probe.HasMissing = draw.Has("Missing");
                Probe.Color      = draw.GetString("Color", "default");
                Probe.Count      = draw.GetInt("Count", -1);
                Probe.Fps        = draw.GetDouble("Fps", -1.0);
                Probe.Flag       = draw.GetBool("Flag");
                if (const IList_t *samples = draw.Get("Samples").AsList())
                {
                    Probe.Samples    = samples->Count();
                    Probe.LastSample = samples->Count() == 0 ? 0.0 : samples->At(samples->Count() - 1).AsDouble();
                }

                Probe.SetStatus        = draw.Set("Selected", Value_t(int64_t(7)));
                Probe.LiteralSetStatus = draw.Set("Color", Value_t("x"));
                Probe.OneWaySetStatus  = draw.Set("Fps", Value_t(1.0));

                ImGui::TextUnformatted("probe");
            }));

        // Draws two items of different sizes, without wrapping them in a group.
        CHECK(Renderers.Register(
            "TwoItems",
            [](const CustomDrawContext_t &)
            {
                ImGui::Dummy(ImVec2(100.0f, 40.0f));
                ImGui::Dummy(ImVec2(60.0f, 10.0f));
            }));

        // Leaves the ImGui stacks unbalanced, then throws.
        CHECK(Renderers.Register(
            "Thrower",
            [](const CustomDrawContext_t &)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 0, 0, 255));
                ImGui::PushID("unbalanced");
                ImGui::BeginGroup();
                ImGui::TextUnformatted("before the exception");
                if (g_Throw)
                    throw std::runtime_error("the host's drawing failed");
                ImGui::EndGroup();
                ImGui::PopID();
                ImGui::PopStyleColor();
            }));

        CHECK(Renderers.Register("Unknown", [](const CustomDrawContext_t &) { throw 42; }));

        Registry.Register("Main", Model);
        Options.CustomRenderers = &Renderers;
    }

    ViewLoadResult_t TryLoad(std::string_view json) { return ViewLoader_t(Controls, &Converters, Options).Load("Test", json); }

    std::unique_ptr<View_t> Load(std::string_view json)
    {
        ViewLoadResult_t result = TryLoad(json);
        if (!result.Ok())
            PrintErrors(result.Errors);
        CHECK(result.Ok());
        return std::move(result.View);
    }

    void Frame(View_t &view)
    {
        Context.RunFrame([&]() { view.Draw(Value_t::FromViewModel(Model.get()), &Registry); });
    }

    ControlRegistry_t Controls;
    ConverterRegistry_t Converters;
    ViewModelRegistry_t Registry;
    CustomRendererRegistry_t Renderers;
    LoadOptions_t Options;
    std::shared_ptr<Main_t> Model = std::make_shared<Main_t>();
    Seen_t Probe;
    ImGuiTestContext_t Context;
};

const char *const kProbeView = R"({
    "Type": "Window", "Title": "Custom", "Size": [400, 300], "Position": [10, 10], "Content": {"Type": "StackPanel", "Children": [
        {"Type": "Text", "Text": "before"},
        {"Type": "Custom", "Name": "Graph", "Renderer": "Probe", "Color": "#00ff00", "Count": 3, "Flag": true,
         "Fps": "{Binding Fps}", "Samples": "{Binding Samples}", "Selected": {"Binding": "Selected", "Mode": "TwoWay"}},
        {"Type": "Text", "Text": "after"}
    ]}
})";

float Height(const Control_t &control)
{
    return control.LastRect().Height();
}

bool Near(float a, float b)
{
    return std::fabs(a - b) < 0.5f;
}

// ----- Tests -----------------------------------------------------------------------------------------------------------------------------

void TheDrawFunctionIsCalledOncePerFrameWithTheDataContext()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(kProbeView);
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    CHECK(fixture.Probe.Calls == 1);
    CHECK(fixture.Probe.Self == fixture.Model.get());
    CHECK(fixture.Probe.Root == fixture.Model.get());
    CHECK(fixture.Probe.Renderer == "Probe");
    CHECK(fixture.Probe.ControlName == "Graph");
    CHECK(fixture.Probe.Origin == "/Content/Children/1");
    CHECK(fixture.Probe.ViewId == "Test");

    fixture.Frame(*view);
    fixture.Frame(*view);
    CHECK(fixture.Probe.Calls == 3);

    // An invisible control is not called.
    const std::unique_ptr<View_t> hidden = fixture.Load(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Probe", "Visible": false}})");
    if (hidden != nullptr)
    {
        fixture.Frame(*hidden);
        CHECK(fixture.Probe.Calls == 3);
    }
    CHECK(fixture.Errors.empty());
}

void ADataContextOfTheNodeReplacesTheOneTheFunctionSees()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Probe", "DataContext": "{Binding Profile}"}})");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    CHECK(fixture.Probe.Calls == 1);
    CHECK(fixture.Probe.Self == &fixture.Model->Profile);
    CHECK(fixture.Probe.Root == fixture.Model.get());
}

void FreePropertiesAreReadEveryCall()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(kProbeView);
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    // Literals: a string, a number, a boolean; an absent member gives the fallback.
    CHECK(fixture.Probe.HasColor);
    CHECK(!fixture.Probe.HasMissing);
    CHECK(fixture.Probe.Color == "#00ff00");
    CHECK(fixture.Probe.Count == 3);
    CHECK(fixture.Probe.Flag);
    // Bindings: a scalar and a list (borrowed for the call).
    CHECK(fixture.Probe.Fps == 60.0);
    CHECK(fixture.Probe.Samples == 3 && fixture.Probe.LastSample == 4.0);

    // ...read again at every call.
    fixture.Model->Fps = 144.5;
    fixture.Model->Samples.push_back(9.0);
    fixture.Frame(*view);
    CHECK(fixture.Probe.Fps == 144.5);
    CHECK(fixture.Probe.Samples == 4 && fixture.Probe.LastSample == 9.0);
    CHECK(fixture.Errors.empty());
}

void ATwoWayFreePropertyIsWrittenBack()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(kProbeView);
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    CHECK(fixture.Probe.SetStatus == BoundSetStatus_e::Ok);
    CHECK(fixture.Model->Selected == 7);
    CHECK(fixture.Probe.LiteralSetStatus == BoundSetStatus_e::NotBound);
    CHECK(fixture.Probe.OneWaySetStatus == BoundSetStatus_e::NotTwoWay);
    CHECK(fixture.Model->Fps == 60.0);
    CHECK(fixture.Errors.empty());
}

void AFreeBindingThatFailsIsReportedOnceWithItsPointer()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Probe", "Fps": "{Binding Missing}"}})");
    if (view == nullptr)
        return;

    for (int frame = 0; frame < 10; ++frame)
        fixture.Frame(*view);
    CHECK(fixture.Probe.Calls == 10);
    CHECK(fixture.Probe.Fps == -1.0); // The binding fails: a null value, so the fallback of the draw function.
    CHECK(fixture.Errors.size() == 1 && fixture.Count("/Content/Fps: {Binding Missing}") == 1);
}

void ALayoutOnlySeesOneItem()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(R"({"Type": "Window", "Title": "x", "Content": {"Type": "StackPanel", "Children": [
        {"Type": "Custom", "Name": "Two", "Renderer": "TwoItems"}, {"Type": "Text", "Name": "After", "Text": "after"}]}})");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    const Control_t *two   = view->FindByName("Two");
    const Control_t *after = view->FindByName("After");
    CHECK(two != nullptr && after != nullptr);
    if (two == nullptr || after == nullptr)
        return;

    // The group of everything the function drew: as wide as the widest item, as tall as both plus the spacing between them.
    CHECK(Near(two->LastRect().Width(), 100.0f));
    CHECK(Height(*two) >= 50.0f && Height(*two) <= 50.0f + ImGui::GetStyle().ItemSpacing.y + 0.5f);
    // The next control is placed below it.
    CHECK(after->LastRect().Min.y >= two->LastRect().Max.y);
}

void ARendererThatIsNotRegisteredIsALoadingError()
{
    Fixture_t fixture;

    ViewLoadResult_t unknown = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Nope"}})");
    CHECK(!unknown.Ok());
    CHECK_SINGLE_ERROR(unknown.Errors, LoadErrorKind_e::InvalidValue, "/Content/Renderer");
    CHECK(unknown.ErrorText().find("unknown renderer \"Nope\"") != std::string::npos);

    // Without a registry in the options, no renderer exists.
    fixture.Options.CustomRenderers = nullptr;
    ViewLoadResult_t none           = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Probe"}})");
    CHECK_SINGLE_ERROR(none.Errors, LoadErrorKind_e::InvalidValue, "/Content/Renderer");
    CHECK(none.ErrorText().find("the host registered none") != std::string::npos);
    fixture.Options.CustomRenderers = &fixture.Renderers;

    // Inside a template or deeper, the pointer follows.
    ViewLoadResult_t deep = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "StackPanel", "Children": [
        {"Type": "Text", "Text": "a"}, {"Type": "Custom", "Renderer": "Nope"}]}})");
    CHECK_SINGLE_ERROR(deep.Errors, LoadErrorKind_e::InvalidValue, "/Content/Children/1/Renderer");
}

void ARendererMustBePresentAndALiteralString()
{
    Fixture_t fixture;

    ViewLoadResult_t missing = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Color": "red"}})");
    CHECK_SINGLE_ERROR(missing.Errors, LoadErrorKind_e::MissingProperty, "/Content");

    ViewLoadResult_t number = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": 3}})");
    CHECK_SINGLE_ERROR(number.Errors, LoadErrorKind_e::InvalidValue, "/Content/Renderer");

    ViewLoadResult_t bound = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "{Binding Name}"}})");
    CHECK_SINGLE_ERROR(bound.Errors, LoadErrorKind_e::NotBindable, "/Content/Renderer");

    ViewLoadResult_t object = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": {"Binding": "Name"}}})");
    CHECK_SINGLE_ERROR(object.Errors, LoadErrorKind_e::NotBindable, "/Content/Renderer");
}

void FreePropertiesAreValidatedWithTheirPointer()
{
    Fixture_t fixture;

    ViewLoadResult_t malformed = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Probe", "Fps": "{Bnding X}"}})");
    CHECK_SINGLE_ERROR(malformed.Errors, LoadErrorKind_e::InvalidBinding, "/Content/Fps");

    ViewLoadResult_t member =
        fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Probe", "Fps": {"Binding": "Fps", "Mode": "Sideways"}}})");
    CHECK(!member.Ok());
    CHECK(HasError(member.Errors, LoadErrorKind_e::InvalidBinding, "/Content/Fps/Mode") || HasError(member.Errors, LoadErrorKind_e::InvalidValue, "/Content/Fps/Mode"));

    ViewLoadResult_t array = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Probe", "Color": [1, 0, 0]}})");
    CHECK_SINGLE_ERROR(array.Errors, LoadErrorKind_e::InvalidValue, "/Content/Color");

    // Several errors are all reported, in document order.
    ViewLoadResult_t several = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Nope", "A": "{Bnding X}", "B": [1]}})");
    CHECK(several.Errors.size() == 3);
    CHECK(HasError(several.Errors, LoadErrorKind_e::InvalidValue, "/Content/Renderer"));
    CHECK(HasError(several.Errors, LoadErrorKind_e::InvalidBinding, "/Content/A"));
    CHECK(HasError(several.Errors, LoadErrorKind_e::InvalidValue, "/Content/B"));

    // Other controls still refuse the members their table does not declare.
    ViewLoadResult_t text = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Text", "Text": "x", "Colour": "red"}})");
    CHECK_SINGLE_ERROR(text.Errors, LoadErrorKind_e::UnknownProperty, "/Content/Colour");
}

void TheBasePropertiesAreNotFreeProperties()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view =
        fixture.Load(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Name": "G", "Class": "wide", "Renderer": "Probe", "Visible": true}})");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    // Name, Class and Visible are the base properties: they are not offered to the function.
    CHECK(fixture.Probe.Calls == 1);
    CHECK(!fixture.Probe.HasColor);
    const Control_t *custom = view->FindByName("G");
    CHECK(custom != nullptr && custom->StyleClass() == "wide");

    // A free property named "Name" or "Type" is not possible: they are the base property and the type.
    ViewLoadResult_t bad = fixture.TryLoad(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Probe", "Name": "not a name"}})");
    CHECK_SINGLE_ERROR(bad.Errors, LoadErrorKind_e::InvalidValue, "/Content/Name");
}

void AnExceptionInTheDrawFunctionIsReportedOnceAndTheFrameSurvives()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(R"({"Type": "Window", "Title": "Throw", "Content": {"Type": "StackPanel", "Children": [
        {"Type": "Custom", "Name": "Bad", "Renderer": "Thrower"},
        {"Type": "Text", "Name": "After", "Text": "drawn after the failure"}
    ]}})");
    if (view == nullptr)
        return;

    g_Throw = true;
    for (int frame = 0; frame < 5; ++frame)
        fixture.Frame(*view); // ImGui asserts at the end of the frame on an unbalanced stack.

    CHECK(fixture.Errors.size() == 1);
    CHECK(fixture.Count("the host's drawing failed") == 1);
    CHECK(fixture.Count("/Content/Children/0 (Custom)") == 1);
    CHECK(fixture.Count("renderer \"Thrower\"") == 1);
    CHECK(!view->FindByName("After")->LastRect().IsEmpty());
    // Nothing is left on the stacks of ImGui.
    ImGuiContext &imgui = *ImGui::GetCurrentContext();
    CHECK(imgui.ColorStack.Size == 0 && imgui.StyleVarStack.Size == 0 && imgui.CurrentWindowStack.Size == 0);

    // Recovered, then failing again: reported again.
    g_Throw = false;
    fixture.Frame(*view);
    CHECK(fixture.Errors.size() == 1);
    g_Throw = true;
    fixture.Frame(*view);
    fixture.Frame(*view);
    CHECK(fixture.Count("the host's drawing failed") == 2);
    g_Throw = true;
}

void ADrawFunctionThatThrowsSomethingElseIsReportedToo()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Custom", "Renderer": "Unknown"}})");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    fixture.Frame(*view);
    CHECK(fixture.Errors.size() == 1 && fixture.Count("unknown exception") == 1);
}

void AViewKeepsItsDrawFunctionAfterItIsUnregistered()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(kProbeView);
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    CHECK(fixture.Probe.Calls == 1);

    CHECK(fixture.Renderers.Unregister("Probe"));
    CHECK(fixture.Renderers.Find("Probe") == nullptr);
    fixture.Frame(*view);
    CHECK(fixture.Probe.Calls == 2);

    // A new view cannot name it any more.
    CHECK(!fixture.TryLoad(kProbeView).Ok());
}

void TheRegistryRefusesWhatIsNotARenderer()
{
    Fixture_t fixture;
    const size_t count = fixture.Renderers.Names().size();
    const auto draw    = [](const CustomDrawContext_t &) {};

    CHECK(!fixture.Renderers.Register("", draw));
    CHECK(!fixture.Renderers.Register("two words", draw));
    CHECK(!fixture.Renderers.Register("1Graph", draw));
    CHECK(!fixture.Renderers.Register("Probe", draw)); // Taken.
    CHECK(!fixture.Renderers.Register("Empty", CustomDraw_t()));
    CHECK(fixture.Renderers.Names().size() == count);
    CHECK(fixture.Errors.empty()); // The log callback, not the queue's error callback.

    CHECK(fixture.Renderers.Register("Graph", draw));
    const std::vector<std::string> names = fixture.Renderers.Names();
    CHECK(names.size() == count + 1 && names.front() == "Probe" && names.back() == "Graph");
    CHECK(!fixture.Renderers.Unregister("Nope"));
    CHECK(fixture.Renderers.Unregister("Graph"));
}

void TheSnapshotAndTheSchemaShowTheFreeProperties()
{
    Fixture_t fixture;
    std::unique_ptr<View_t> view = fixture.Load(kProbeView);
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    const ControlSnapshot_t snapshot = view->Snapshot(Value_t::FromViewModel(fixture.Model.get()), &fixture.Registry);
    const ControlSnapshot_t &custom  = snapshot.Children[0].Children[1];
    CHECK(custom.Type == "Custom" && custom.Name == "Graph");

    auto find = [&](std::string_view name) -> const PropertySnapshot_t *
    {
        for (const PropertySnapshot_t &property : custom.Properties)
        {
            if (property.Name == name)
                return &property;
        }
        return nullptr;
    };

    const PropertySnapshot_t *renderer = find("Renderer");
    const PropertySnapshot_t *color    = find("Color");
    const PropertySnapshot_t *fps      = find("Fps");
    CHECK(renderer != nullptr && renderer->Value.AsString() == "Probe" && !renderer->IsBound);
    CHECK(color != nullptr && color->Value.AsString() == "#00ff00" && !color->IsBound);
    CHECK(fps != nullptr && fps->Value.AsDouble() == 60.0 && fps->IsBound && fps->Binding == "{Binding Fps}");
    // The free properties come after the declared ones, in document order.
    CHECK(custom.Properties.size() >= 3 && custom.Properties.back().Name == "Selected");

    const std::string schema = fixture.Controls.Describe();
    CHECK(schema.find("\"Type\":\"Custom\"") != std::string::npos);
    CHECK(schema.find("\"FreeProperties\"") != std::string::npos);
    // Only the Custom type accepts free properties.
    CHECK(fixture.Controls.Find("Text")->Describe().find("FreeProperties") == std::string::npos);
    CHECK(fixture.Controls.Find("Custom")->AcceptsFreeProperties());
    CHECK(!fixture.Controls.Find("Text")->AcceptsFreeProperties());
}

// A control of the host that accepts free properties, declared without nlohmann-json.
class Bag_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Bag_t> &type)
    {
        type.Property("Label", &Bag_t::_Label);
        type.FreeProperties(&Bag_t::_Free);
    }

    static int Last;

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        Last = static_cast<int>(_Free.Get("N", context.Binding()).AsInt(-1));
        ImGui::TextUnformatted(_Label.Get(context.Binding()).c_str());
    }

  private:
    Bound_t<std::string> _Label;
    FreeProperties_t _Free;
};

int Bag_t::Last = 0;

class TwiceDeclared_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<TwiceDeclared_t> &type)
    {
        type.FreeProperties(&TwiceDeclared_t::_A);
        type.FreeProperties(&TwiceDeclared_t::_B);
    }

  protected:
    void OnDraw(const DrawContext_t &) override {}

  private:
    FreeProperties_t _A;
    FreeProperties_t _B;
};

void AHostControlCanAcceptFreeProperties()
{
    Fixture_t fixture;
    CHECK(fixture.Controls.Register<Bag_t>("Bag"));
    CHECK(!fixture.Controls.Register<TwiceDeclared_t>("TwiceDeclared"));

    // A table property wins over a free one of the same name, and the loader fills the member of every instance (compile once, instantiate twice).
    const ViewLoader_t loader(fixture.Controls, &fixture.Converters, fixture.Options);
    DocumentResult_t parsed = ParseJsonDocument(R"({"Type": "Window", "Title": "x", "Content": {"Type": "Bag", "Label": "bag", "N": "{Binding Selected}"}})", LoadLimits_t());
    CHECK(parsed.Ok);
    const CompiledView_t compiled = loader.Compile(parsed.Document);
    CHECK(compiled.Ok);
    if (!compiled.Ok)
        return;

    ViewLoadResult_t first  = loader.Instantiate("A", compiled);
    ViewLoadResult_t second = loader.Instantiate("B", compiled);
    CHECK(first.Ok() && second.Ok());
    if (!first.Ok() || !second.Ok())
        return;

    fixture.Model->Selected = 5;
    fixture.Frame(*first.View);
    CHECK(Bag_t::Last == 5);
    fixture.Model->Selected = 6;
    fixture.Frame(*second.View);
    CHECK(Bag_t::Last == 6);

    // A node without any free property still has the (empty) member.
    ViewLoadResult_t none = loader.Load("C", R"({"Type": "Window", "Title": "x", "Content": {"Type": "Bag", "Label": "bag"}})");
    CHECK(none.Ok());
    if (none.Ok())
    {
        fixture.Frame(*none.View);
        CHECK(Bag_t::Last == -1);
    }
    CHECK(fixture.Errors.empty());
}

const TestCase_t g_Tests[] = {
    TEST_CASE(TheDrawFunctionIsCalledOncePerFrameWithTheDataContext),
    TEST_CASE(ADataContextOfTheNodeReplacesTheOneTheFunctionSees),
    TEST_CASE(FreePropertiesAreReadEveryCall),
    TEST_CASE(ATwoWayFreePropertyIsWrittenBack),
    TEST_CASE(AFreeBindingThatFailsIsReportedOnceWithItsPointer),
    TEST_CASE(ALayoutOnlySeesOneItem),
    TEST_CASE(ARendererThatIsNotRegisteredIsALoadingError),
    TEST_CASE(ARendererMustBePresentAndALiteralString),
    TEST_CASE(FreePropertiesAreValidatedWithTheirPointer),
    TEST_CASE(TheBasePropertiesAreNotFreeProperties),
    TEST_CASE(AnExceptionInTheDrawFunctionIsReportedOnceAndTheFrameSurvives),
    TEST_CASE(ADrawFunctionThatThrowsSomethingElseIsReportedToo),
    TEST_CASE(AViewKeepsItsDrawFunctionAfterItIsUnregistered),
    TEST_CASE(TheRegistryRefusesWhatIsNotARenderer),
    TEST_CASE(TheSnapshotAndTheSchemaShowTheFreeProperties),
    TEST_CASE(AHostControlCanAcceptFreeProperties),
};

} // namespace

int main()
{
    return RunTests("custom_test", g_Tests);
}
