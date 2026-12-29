#include "ControlTestSupport.h"

#include <OverlayUi/Document.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

// This file does not include nlohmann-json: the host controls below declare their tables with the public headers only.

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

// ----- Host controls ---------------------------------------------------------------------------------------------------------------------

enum class Direction_e
{
    Left,
    Right,
};

// Every kind of value property, one of them required.
class Gauge_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Gauge_t> &type)
    {
        type.Property("Value", &Gauge_t::_Value).Required().Describe("Between 0 and 1");
        type.Property("Label", &Gauge_t::_Label).Default(std::string("Gauge"));
        type.Property("Steps", &Gauge_t::_Steps).Default(10);
        type.Property("Size", &Gauge_t::_Size).Default(ImVec2(100.0f, 20.0f));
        type.Property("Item", &Gauge_t::_Item);
        type.Enum("Direction", &Gauge_t::_Direction, {{"Left", Direction_e::Left}, {"Right", Direction_e::Right}});
        type.Flags("Options", &Gauge_t::_Options, {{"Smooth", 1}, {"Ticks", 2}, {"Both", 3}});
    }

    const Bound_t<double> &Value() const { return _Value; }
    const Bound_t<std::string> &Label() const { return _Label; }
    int Steps() const { return _Steps; }
    ImVec2 Size() const { return _Size; }
    const Bound_t<Value_t> &Item() const { return _Item; }
    Direction_e Direction() const { return _Direction; }
    int Options() const { return _Options; }

  protected:
    void OnDraw(const DrawContext_t &) override {}

  private:
    Bound_t<double> _Value;
    Bound_t<std::string> _Label;
    int _Steps = 0;
    ImVec2 _Size;
    Bound_t<Value_t> _Item;
    Direction_e _Direction = Direction_e::Right; // The table says Left: the table wins.
    int _Options           = 0;
};

// A control that instantiates a template several times, and has two content slots.
class Repeater_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Repeater_t> &type)
    {
        type.Content("Header");
        type.Children("Items");
        type.Template("ItemTemplate", &Repeater_t::_ItemTemplate);
    }

    const std::shared_ptr<const ControlDesc_t> &ItemTemplate() const { return _ItemTemplate; }

  protected:
    void OnDraw(const DrawContext_t &) override {}

  private:
    std::shared_ptr<const ControlDesc_t> _ItemTemplate;
};

int g_LiveCounted    = 0;
int g_CreatedCounted = 0;

class Counted_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Counted_t> &type) { type.Property("ThrowOnInit", &Counted_t::_ThrowOnInit); }

    Counted_t()
    {
        ++g_LiveCounted;
        ++g_CreatedCounted;
    }
    ~Counted_t() override { --g_LiveCounted; }

  protected:
    void OnInitialized() override
    {
        if (_ThrowOnInit)
            throw std::runtime_error("refused by the host");
    }

    void OnDraw(const DrawContext_t &) override {}

  private:
    bool _ThrowOnInit = false;
};

struct LoaderFixture_t : QueueFixture_t
{
    LoaderFixture_t()
    {
        CHECK(Controls.Register<Gauge_t>("Gauge"));
        CHECK(Controls.Register<Repeater_t>("Repeater"));
        CHECK(Controls.Register<Counted_t>("Counted"));
    }

    ViewLoadResult_t Load(std::string_view json) const { return ViewLoader_t(Controls, &Converters).Load("Test", json); }
    std::vector<LoadError_t> LoadErrors(std::string_view json) const { return Load(json).Errors; }

    ControlRegistry_t Controls;
    ConverterRegistry_t Converters;
};

// ----- The document --------------------------------------------------------------------------------------------------------------------

void DocumentParsing()
{
    const DocumentResult_t parsed = ParseJsonDocument(R"({"b": true, "i": -3, "u": 18446744073709551615, "d": 2.5, "s": "x", "a": [1, null], "o": {"k": "v"}})");
    CHECK(parsed.Ok);
    const DocValue_t &root = parsed.Document;
    CHECK(root.IsObject() && root.Members().size() == 7);
    CHECK(root.Members()[0].Key == "b" && root.Members()[6].Key == "o"); // Order kept.
    CHECK(root.Find("b")->GetBool());
    CHECK(root.Find("i")->Kind() == DocKind_e::Int && root.Find("i")->GetInt() == -3);
    CHECK(root.Find("u")->Kind() == DocKind_e::Double); // Beyond int64_t.
    CHECK(root.Find("d")->Kind() == DocKind_e::Double && root.Find("d")->GetDouble() == 2.5);
    CHECK(root.Find("s")->GetString() == "x");
    CHECK(root.Find("a")->Items().size() == 2 && root.Find("a")->Items()[1].IsNull());
    CHECK(root.Find("o")->Find("k")->GetString() == "v");
    CHECK(root.Find("missing") == nullptr);
    CHECK(root.ToJson() == R"({"b":true,"i":-3,"u":1.8446744073709552e+19,"d":2.5,"s":"x","a":[1,null],"o":{"k":"v"}})");

    // A syntax error has a byte position and the pointer of where the parser was.
    const DocumentResult_t broken = ParseJsonDocument(R"({"Type": "Window", "Content": [1, }})");
    CHECK(!broken.Ok && broken.Error.Kind == LoadErrorKind_e::Syntax);
    CHECK(broken.Error.Position == 34); // The closing brace that follows "1, ".
    CHECK(broken.Error.Pointer == "/Content/1");

    // A repeated key is refused, with its pointer.
    const DocumentResult_t repeated = ParseJsonDocument(R"({"Content": {"Text": "a", "Text": "b"}})");
    CHECK(!repeated.Ok && repeated.Error.Kind == LoadErrorKind_e::Syntax && repeated.Error.Pointer == "/Content/Text");

    CHECK(!ParseJsonDocument("").Ok);
    CHECK(!ParseJsonDocument(R"({"a": 1} trailing)").Ok);

    // Pointers escape '~' and '/'.
    CHECK(AppendPointer("/a", "b/c~d") == "/a/b~1c~0d");
    CHECK(AppendPointer("", size_t(3)) == "/3");
}

void DocumentLimits()
{
    LoadLimits_t limits;
    limits.MaxDocumentBytes = 16;
    DocumentResult_t result = ParseJsonDocument(R"({"Type": "Window", "Title": "x"})", limits);
    CHECK(!result.Ok && result.Error.Kind == LoadErrorKind_e::Limit && result.Error.Pointer.empty());

    limits          = LoadLimits_t();
    limits.MaxDepth = 3;
    CHECK(ParseJsonDocument("[[[1]]]", limits).Ok);
    result = ParseJsonDocument("[[[[1]]]]", limits);
    CHECK(!result.Ok && result.Error.Kind == LoadErrorKind_e::Limit && result.Error.Pointer == "/0/0/0");

    limits          = LoadLimits_t();
    limits.MaxNodes = 4;
    CHECK(ParseJsonDocument("[1, 2, 3]", limits).Ok);
    result = ParseJsonDocument(R"({"a": [1, 2, 3, 4]})", limits);
    CHECK(!result.Ok && result.Error.Kind == LoadErrorKind_e::Limit && result.Error.Pointer == "/a/2");

    // A deep document is refused while it is read: it is never built (no deep recursion afterwards).
    std::string deep(100000, '[');
    result = ParseJsonDocument(deep);
    CHECK(!result.Ok && result.Error.Kind == LoadErrorKind_e::Limit);
}

// ----- Loading errors, each with its pointer -------------------------------------------------------------------------------------------------

void ErrorUnknownType()
{
    LoaderFixture_t fixture;
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(R"({"Type": "Window", "Content": {"Type": "StackPanel", "Children": [{"Type": "Text"}, {"Type": "Txt"}]}})"),
        LoadErrorKind_e::UnknownType,
        "/Content/Children/1/Type");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": 3})"), LoadErrorKind_e::InvalidValue, "/Type");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Content": {}})"), LoadErrorKind_e::MissingProperty, "");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Content": "Text"})"), LoadErrorKind_e::InvalidValue, "/Content");
}

void ErrorUnknownProperty()
{
    LoaderFixture_t fixture;
    const std::vector<LoadError_t> errors = fixture.LoadErrors(R"({"Type": "Window", "Content": {"Type": "StackPanel", "Children": [{"Type": "Text", "Txt": "a"}]}})");
    CHECK_SINGLE_ERROR(errors, LoadErrorKind_e::UnknownProperty, "/Content/Children/0/Txt");
    CHECK(errors.size() == 1 && errors[0].ToString() == "/Content/Children/0/Txt: \"Text\" has no property \"Txt\"");

    // Another type's property is unknown here.
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Text", "Children": []})"), LoadErrorKind_e::UnknownProperty, "/Children");
}

void ErrorInvalidValue()
{
    LoaderFixture_t fixture;
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Size": "big"})"), LoadErrorKind_e::InvalidValue, "/Size");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Size": [1, 2, 3]})"), LoadErrorKind_e::InvalidValue, "/Size");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Closable": "maybe"})"), LoadErrorKind_e::InvalidValue, "/Closable");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Title": [1]})"), LoadErrorKind_e::InvalidValue, "/Title");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Visible": "yes"})"), LoadErrorKind_e::InvalidValue, "/Visible");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Text", "Visible": null})"), LoadErrorKind_e::InvalidValue, "/Visible");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "StackPanel", "Children": {"Type": "Text"}})"), LoadErrorKind_e::InvalidValue, "/Children");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "StackPanel", "Children": [42]})"), LoadErrorKind_e::InvalidValue, "/Children/0");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "StackPanel", "Orientation": "Diagonal"})"), LoadErrorKind_e::InvalidValue, "/Orientation");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Flags": ["NoResize", "NoSuchFlag"]})"), LoadErrorKind_e::InvalidValue, "/Flags/1");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Name": "1st"})"), LoadErrorKind_e::InvalidValue, "/Name");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Gauge", "Value": 1, "Steps": 2.5})"), LoadErrorKind_e::InvalidValue, "/Steps");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Gauge", "Value": 1, "Steps": 99999999999})"), LoadErrorKind_e::InvalidValue, "/Steps");
    // An object that is not a binding.
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Text", "Text": {"Path": "X", "Mode": "OneWay"}, "Wrap": {"Mode": "TwoWay"}})"), LoadErrorKind_e::InvalidValue, "/Wrap");
}

void ErrorNotBindable()
{
    LoaderFixture_t fixture;
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Name": "{Binding X}"})"), LoadErrorKind_e::NotBindable, "/Name");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Closable": "{Binding CanClose}"})"), LoadErrorKind_e::NotBindable, "/Closable");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Text", "Wrap": {"Binding": "X"}})"), LoadErrorKind_e::NotBindable, "/Wrap");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Size": {"Binding": "X"}})"), LoadErrorKind_e::NotBindable, "/Size");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "StackPanel", "Orientation": "{Binding X}"})"), LoadErrorKind_e::NotBindable, "/Orientation");
}

void ErrorMissingProperty()
{
    LoaderFixture_t fixture;
    const std::vector<LoadError_t> errors = fixture.LoadErrors(R"({"Type": "StackPanel", "Children": [{"Type": "Gauge", "Label": "x"}]})");
    CHECK_SINGLE_ERROR(errors, LoadErrorKind_e::MissingProperty, "/Children/0");
    CHECK(errors.size() == 1 && errors[0].Message.find("\"Value\"") != std::string::npos);
}

void ErrorInvalidBinding()
{
    LoaderFixture_t fixture;
    // Short form.
    std::vector<LoadError_t> errors = fixture.LoadErrors(R"({"Type": "Window", "Content": {"Type": "Text", "Text": "{Bnding Title}"}})");
    CHECK_SINGLE_ERROR(errors, LoadErrorKind_e::InvalidBinding, "/Content/Text");
    CHECK(errors.size() == 1 && errors[0].Message.find("at byte") != std::string::npos);
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Text", "Text": "{Binding Title, Mode=Sometimes}"})"), LoadErrorKind_e::InvalidBinding, "/Text");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Text", "Text": "{Binding Title, Converter=Missing}"})"), LoadErrorKind_e::InvalidBinding, "/Text");
}

void ErrorInvalidBindingObjectForm()
{
    LoaderFixture_t fixture;
    // The pointer goes down to the member of the binding object.
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Visible": {"Binding": "IsOpen", "Mod": "TwoWay"}})"), LoadErrorKind_e::InvalidBinding, "/Visible/Mod");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Visible": {"Binding": "IsOpen", "Mode": "Always"}})"), LoadErrorKind_e::InvalidBinding, "/Visible/Mode");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Visible": {"Binding": "Is Open"}})"), LoadErrorKind_e::InvalidBinding, "/Visible/Binding");
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Visible": {"Binding": "IsOpen", "Mode": ["TwoWay"]}})"), LoadErrorKind_e::InvalidBinding, "/Visible/Mode");
    // A TwoWay binding through a converter without inverse: refused when created, at the property.
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(R"({"Type": "Window", "Visible": {"Binding": "Name", "Mode": "TwoWay", "Converter": "IsEmpty"}})"),
        LoadErrorKind_e::InvalidBinding,
        "/Visible");
    // A Fallback that does not convert to the type of the property.
    CHECK_SINGLE_ERROR(fixture.LoadErrors(R"({"Type": "Window", "Visible": {"Binding": "IsOpen", "Fallback": "maybe"}})"), LoadErrorKind_e::InvalidBinding, "/Visible");
}

void ErrorDuplicateName()
{
    LoaderFixture_t fixture;
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(
            R"({"Type": "StackPanel", "Name": "Main", "Children": [{"Type": "Text", "Name": "A"}, {"Type": "StackPanel", "Children": [{"Type": "Text", "Name": "A"}]}]})"),
        LoadErrorKind_e::DuplicateName,
        "/Children/1/Children/0/Name");
}

void AllErrorsAreCollectedInDocumentOrder()
{
    LoaderFixture_t fixture;
    const ViewLoadResult_t result = fixture.Load(R"({
        "Type": "Window",
        "Size": "big",
        "Bogus": 1,
        "Content": {"Type": "StackPanel", "Children": [
            {"Type": "Nope"},
            {"Type": "Text", "Text": "{Binding}", "Wrap": "{Binding X}"},
            {"Type": "Gauge"}
        ]}
    })");
    CHECK(!result.Ok());
    CHECK(result.Errors.size() == 5);
    if (result.Errors.size() == 5)
    {
        CHECK(result.Errors[0].Pointer == "/Size" && result.Errors[0].Kind == LoadErrorKind_e::InvalidValue);
        CHECK(result.Errors[1].Pointer == "/Bogus" && result.Errors[1].Kind == LoadErrorKind_e::UnknownProperty);
        CHECK(result.Errors[2].Pointer == "/Content/Children/0/Type" && result.Errors[2].Kind == LoadErrorKind_e::UnknownType);
        CHECK(result.Errors[3].Pointer == "/Content/Children/1/Wrap" && result.Errors[3].Kind == LoadErrorKind_e::NotBindable);
        CHECK(result.Errors[4].Pointer == "/Content/Children/2" && result.Errors[4].Kind == LoadErrorKind_e::MissingProperty);
    }
    else
    {
        PrintErrors(result.Errors);
    }
    CHECK(result.ErrorText().find("/Bogus: ") != std::string::npos);

    // The check stops after MaxErrors.
    LoadOptions_t options;
    options.MaxErrors = 2;
    const CompiledView_t compiled =
        ViewLoader_t(fixture.Controls, &fixture.Converters, options).Compile(ParseJsonDocument(R"({"Type": "StackPanel", "A": 1, "B": 2, "C": 3, "D": 4})").Document);
    CHECK(!compiled.Ok && compiled.Errors.size() == 3 && compiled.Errors[2].Message.find("too many errors") != std::string::npos);
}

void ControlLimits()
{
    LoaderFixture_t fixture;

    // Controls nested deeper than the limit (a document built by another syntax is checked too).
    DocValue_t node = DocValue_t::Object({{"Type", DocValue_t::String("Text")}});
    for (int i = 0; i < 5; ++i)
        node = DocValue_t::Object({{"Type", DocValue_t::String("Window")}, {"Content", std::move(node)}});

    LoadOptions_t options;
    options.Limits.MaxDepth       = 4;
    const CompiledView_t compiled = ViewLoader_t(fixture.Controls, &fixture.Converters, options).Compile(node);
    CHECK(!compiled.Ok && HasError(compiled.Errors, LoadErrorKind_e::Limit, "/Content/Content/Content/Content"));

    options.Limits.MaxDepth = 6;
    CHECK(ViewLoader_t(fixture.Controls, &fixture.Converters, options).Compile(node).Ok);

    // The text limits apply to Load.
    options                         = LoadOptions_t();
    options.Limits.MaxDocumentBytes = 10;
    const ViewLoadResult_t tooLong  = ViewLoader_t(fixture.Controls, &fixture.Converters, options).Load("V", R"({"Type": "Text"})");
    CHECK(!tooLong.Ok() && tooLong.Errors.size() == 1 && tooLong.Errors[0].Kind == LoadErrorKind_e::Limit);
}

// ----- What is loaded ----------------------------------------------------------------------------------------------------------------------

void PropertiesOfAHostControl()
{
    LoaderFixture_t fixture;

    // Defaults: the table, not the member initializers.
    ViewLoadResult_t result = fixture.Load(R"({"Type": "Gauge", "Value": 0.5})");
    CHECK(result.Ok());
    if (!result.Ok())
        return;
    auto *gauge = static_cast<Gauge_t *>(&result.View->Root());
    CHECK(gauge->TypeName() == "Gauge");
    CHECK(!gauge->Value().IsBound() && gauge->Value().Literal() == 0.5);
    CHECK(gauge->Label().Literal() == "Gauge");
    CHECK(gauge->Steps() == 10);
    CHECK(gauge->Size().x == 100.0f && gauge->Size().y == 20.0f);
    CHECK(gauge->Direction() == Direction_e::Left);
    CHECK(gauge->Options() == 0);
    CHECK(result.View->Description().IsGiven("Value") && !result.View->Description().IsGiven("Label"));

    // Every form of value.
    result = fixture.Load(R"({"Type": "Gauge", "Name": "G", "Class": "big", "Value": "{Binding Ratio, Fallback=0.25}", "Label": "{{literal}",
                              "Steps": "12", "Size": "3, 4", "Item": {"Binding": "Selected", "Source": "Root"}, "Direction": "Right", "Options": "Smooth|Ticks"})");
    CHECK(result.Ok());
    if (!result.Ok())
    {
        PrintErrors(result.Errors);
        return;
    }
    gauge = static_cast<Gauge_t *>(&result.View->Root());
    CHECK(gauge->Name() == "G" && gauge->StyleClass() == "big" && gauge->Origin().empty());
    CHECK(gauge->Value().IsBound() && gauge->Value().Binding()->Spec().Origin == "/Value");
    CHECK(gauge->Label().Literal() == "{literal}");
    CHECK(gauge->Steps() == 12);
    CHECK(gauge->Size().x == 3.0f && gauge->Size().y == 4.0f);
    CHECK(gauge->Item().IsBound() && gauge->Item().Binding()->Source() == BindingSource_e::Root && gauge->Item().Binding()->Spec().Origin == "/Item");
    CHECK(gauge->Direction() == Direction_e::Right);
    CHECK(gauge->Options() == 3);

    result = fixture.Load(R"({"Type": "Gauge", "Value": 1, "Options": ["Ticks"]})");
    CHECK(result.Ok() && static_cast<Gauge_t *>(&result.View->Root())->Options() == 2);
}

void ContentSlotsAndTemplates()
{
    LoaderFixture_t fixture;
    const ViewLoadResult_t result = fixture.Load(R"({
        "Type": "Repeater", "Name": "List",
        "Items": [{"Type": "Text", "Name": "First"}, {"Type": "Text"}],
        "Header": {"Type": "Text", "Name": "Title"},
        "ItemTemplate": {"Type": "StackPanel", "Children": [{"Type": "Text", "Name": "Title"}, {"Type": "Counted"}]}
    })");
    CHECK(result.Ok());
    if (!result.Ok())
    {
        PrintErrors(result.Errors);
        return;
    }

    // Children in document order, each with its slot (Header is slot 0, Items slot 1: declaration order).
    const Control_t &root = result.View->Root();
    CHECK(root.Children().size() == 3);
    if (root.Children().size() == 3)
    {
        CHECK(root.Children()[0]->Name() == "First" && root.Children()[0]->Slot() == 1 && root.Children()[0]->IndexInParent() == 0);
        CHECK(root.Children()[1]->Slot() == 1 && root.Children()[1]->Origin() == "/Items/1");
        CHECK(root.Children()[2]->Name() == "Title" && root.Children()[2]->Slot() == 0 && root.Children()[2]->Parent() == &root);
    }

    // The template is validated but not instantiated; its names are a scope of their own ("Title" is used outside too).
    const auto *repeater = static_cast<const Repeater_t *>(&root);
    CHECK(repeater->ItemTemplate() != nullptr && repeater->ItemTemplate()->Origin() == "/ItemTemplate");
    CHECK(g_LiveCounted == 0);

    // Instantiated several times, from the same description.
    g_CreatedCounted = 0;
    {
        std::unique_ptr<Control_t> first  = repeater->ItemTemplate()->Instantiate();
        std::unique_ptr<Control_t> second = repeater->ItemTemplate()->Instantiate();
        CHECK(first != nullptr && second != nullptr && first.get() != second.get());
        CHECK(first->Description() == second->Description());
        CHECK(first->FindByName("Title") != nullptr && first->FindByName("Title") != second->FindByName("Title"));
        CHECK(g_LiveCounted == 2 && g_CreatedCounted == 2);
    }
    CHECK(g_LiveCounted == 0);

    // An absent template is null; a Template property is checked like the rest, with its pointer.
    CHECK(static_cast<const Repeater_t &>(fixture.Load(R"({"Type": "Repeater"})").View->Root()).ItemTemplate() == nullptr);
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(R"({"Type": "Repeater", "ItemTemplate": {"Type": "StackPanel", "Children": [{"Type": "Text", "Txet": 1}]}})"),
        LoadErrorKind_e::UnknownProperty,
        "/ItemTemplate/Children/0/Txet");
    // Duplicate names inside one template are refused.
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(R"({"Type": "Repeater", "ItemTemplate": {"Type": "StackPanel", "Children": [{"Type": "Text", "Name": "A"}, {"Type": "Text", "Name": "A"}]}})"),
        LoadErrorKind_e::DuplicateName,
        "/ItemTemplate/Children/1/Name");
}

void HostControlsAreDestroyedWhenLoadingFails()
{
    LoaderFixture_t fixture;
    g_CreatedCounted = 0;

    // A validation error: nothing is created at all.
    CHECK_SINGLE_ERROR(
        fixture.LoadErrors(R"({"Type": "StackPanel", "Children": [{"Type": "Counted"}, {"Type": "Counted"}, {"Type": "Unknown"}]})"),
        LoadErrorKind_e::UnknownType,
        "/Children/2/Type");
    CHECK(g_CreatedCounted == 0 && g_LiveCounted == 0);

    // The host's code fails after two controls were created: they are destroyed, and the error is returned (not reported).
    const ViewLoadResult_t failed = fixture.Load(R"({"Type": "StackPanel", "Children": [{"Type": "Counted"}, {"Type": "Counted"}, {"Type": "Counted", "ThrowOnInit": true}]})");
    CHECK(!failed.Ok());
    CHECK(failed.Errors.size() == 1 && failed.Errors[0].Kind == LoadErrorKind_e::Failed && failed.Errors[0].Message.find("refused by the host") != std::string::npos);
    CHECK(g_CreatedCounted == 3 && g_LiveCounted == 0);
    CHECK(fixture.Errors.empty());

    // A view that loads: its controls live as long as the view.
    {
        const ViewLoadResult_t loaded = fixture.Load(R"({"Type": "StackPanel", "Children": [{"Type": "Counted"}, {"Type": "Counted"}]})");
        CHECK(loaded.Ok() && g_LiveCounted == 2);
    }
    CHECK(g_LiveCounted == 0);
}

void ViewPropertiesAreForTheRootOnly()
{
    LoaderFixture_t fixture;
    LoadOptions_t options;
    options.ViewProperties = {"ShowWhen", "Styles"};
    const ViewLoader_t loader(fixture.Controls, &fixture.Converters, options);

    const ViewLoadResult_t result = loader.Load("V", R"({"Type": "Window", "ShowWhen": "Always", "Styles": {"Button": {"FrameRounding": 3}}, "Title": "x"})");
    CHECK(result.Ok());
    if (result.Ok())
    {
        CHECK(result.View->ViewProperties().size() == 2);
        CHECK(result.View->FindViewProperty("ShowWhen") != nullptr && result.View->FindViewProperty("ShowWhen")->GetString() == "Always");
        CHECK(result.View->FindViewProperty("Styles")->Find("Button")->Find("FrameRounding")->GetInt() == 3);
        CHECK(result.View->FindViewProperty("Title") == nullptr);
    }

    // Below the root they are ordinary (unknown) properties.
    CHECK_SINGLE_ERROR(loader.Load("V", R"({"Type": "Window", "Content": {"Type": "Text", "ShowWhen": "Always"}})").Errors, LoadErrorKind_e::UnknownProperty, "/Content/ShowWhen");
}

void CompileOnceInstantiateTwice()
{
    LoaderFixture_t fixture;
    const ViewLoader_t loader(fixture.Controls, &fixture.Converters);
    const DocumentResult_t parsed = ParseJsonDocument(R"({"Type": "StackPanel", "Children": [{"Type": "Counted"}]})");
    const CompiledView_t compiled = loader.Compile(parsed.Document);
    CHECK(compiled.Ok);

    const ViewLoadResult_t a = loader.Instantiate("A", compiled);
    const ViewLoadResult_t b = loader.Instantiate("B", compiled);
    CHECK(a.Ok() && b.Ok() && g_LiveCounted == 2);
    CHECK(&a.View->Description() == &b.View->Description());
    CHECK(a.View->Id() == "A" && b.View->Id() == "B");
}

void TheRegistry()
{
    QueueFixture_t fixture;

    struct BadName_t final : Control_t
    {
        static void Declare(ControlTypeBuilder_t<BadName_t> &type) { type.Property("Not valid", &BadName_t::_Value); }
        void OnDraw(const DrawContext_t &) override {}
        bool _Value = false;
    };
    struct Twice_t final : Control_t
    {
        static void Declare(ControlTypeBuilder_t<Twice_t> &type)
        {
            type.Property("A", &Twice_t::_Value);
            type.Property("A", &Twice_t::_Value);
        }
        void OnDraw(const DrawContext_t &) override {}
        bool _Value = false;
    };
    struct Shadows_t final : Control_t
    {
        static void Declare(ControlTypeBuilder_t<Shadows_t> &type) { type.Property("Visible", &Shadows_t::_Value); }
        void OnDraw(const DrawContext_t &) override {}
        bool _Value = false;
    };
    struct Reserved_t final : Control_t
    {
        static void Declare(ControlTypeBuilder_t<Reserved_t> &type) { type.Property("Type", &Reserved_t::_Value); }
        void OnDraw(const DrawContext_t &) override {}
        bool _Value = false;
    };

    ControlRegistry_t registry;
    // The built-in controls: the ones of the core first, then those that the other slices register (not listed here, so that adding a control does not
    // touch this test).
    const std::vector<std::string> builtIns = registry.Names();
    CHECK((builtIns.size() >= 3 && builtIns[0] == "Window" && builtIns[1] == "StackPanel" && builtIns[2] == "Text"));
    CHECK(!registry.Register<BadName_t>("Bad"));
    CHECK(!registry.Register<Twice_t>("Twice"));
    CHECK(!registry.Register<Shadows_t>("Shadows"));
    CHECK(!registry.Register<Reserved_t>("Reserved"));
    CHECK(!registry.Register<Gauge_t>("Text"));       // Taken.
    CHECK(!registry.Register<Gauge_t>("Not a name")); // Not an identifier.
    CHECK(registry.Register<Gauge_t>("Gauge"));
    CHECK(registry.Find("Gauge") != nullptr && registry.Find("Gauge")->Find("Value")->IsRequired());

    // A view keeps its types alive after they are unregistered.
    ConverterRegistry_t converters;
    ViewLoadResult_t view = ViewLoader_t(registry, &converters).Load("V", R"({"Type": "Gauge", "Value": 1})");
    CHECK(view.Ok());
    CHECK(registry.Unregister("Gauge") && !registry.Unregister("Gauge"));
    CHECK(view.View->Root().TypeName() == "Gauge");
    CHECK_SINGLE_ERROR(ViewLoader_t(registry, &converters).Load("V", R"({"Type": "Gauge", "Value": 1})").Errors, LoadErrorKind_e::UnknownType, "/Type");

    ControlRegistry_t empty(false);
    CHECK(empty.Names().empty());
}

void DescribeControls()
{
    LoaderFixture_t fixture;
    const std::string description = fixture.Controls.Describe();

    // The base properties first, then the type's, with their kind, default and description.
    CHECK(description.find(R"({"Controls":[{"Type":"Window","Properties":[{"Name":"Name","Type":"String","Bindable":false,"Required":false,"Default":"")") == 0);
    CHECK(description.find(R"({"Name":"Visible","Type":"Bool","Bindable":true,"Required":false,"Default":true,)") != std::string::npos);
    CHECK(description.find(R"({"Name":"Title","Type":"String","Bindable":true,"Required":false,"Default":"","Description":"Title bar text"})") != std::string::npos);
    CHECK(description.find(R"({"Name":"Content","Type":"Control","Content":"Content","Required":false})") != std::string::npos);
    CHECK(
        description.find(R"({"Name":"Orientation","Type":"Enum","Bindable":false,"Required":false,"Default":"Vertical","Values":["Vertical","Horizontal"]})") != std::string::npos);
    CHECK(description.find(R"({"Name":"Value","Type":"Double","Bindable":true,"Required":true,"Description":"Between 0 and 1"})") != std::string::npos);
    CHECK(description.find(R"({"Name":"Size","Type":"Vec2","Bindable":false,"Required":false,"Default":[100.0,20.0]})") != std::string::npos);
    CHECK(description.find(R"({"Name":"ItemTemplate","Type":"Control","Content":"Template","Required":false})") != std::string::npos);
    CHECK(description.find(R"({"Name":"Options","Type":"Flags","Bindable":false,"Required":false,"Default":"","Values":["Smooth","Ticks","Both"]})") != std::string::npos);

    // One type alone.
    CHECK(fixture.Controls.Find("Text")->Describe().find(R"({"Type":"Text","Properties":[)") == 0);
}

const TestCase_t g_Tests[] = {
    TEST_CASE(DocumentParsing),
    TEST_CASE(DocumentLimits),
    TEST_CASE(ErrorUnknownType),
    TEST_CASE(ErrorUnknownProperty),
    TEST_CASE(ErrorInvalidValue),
    TEST_CASE(ErrorNotBindable),
    TEST_CASE(ErrorMissingProperty),
    TEST_CASE(ErrorInvalidBinding),
    TEST_CASE(ErrorInvalidBindingObjectForm),
    TEST_CASE(ErrorDuplicateName),
    TEST_CASE(AllErrorsAreCollectedInDocumentOrder),
    TEST_CASE(ControlLimits),
    TEST_CASE(PropertiesOfAHostControl),
    TEST_CASE(ContentSlotsAndTemplates),
    TEST_CASE(HostControlsAreDestroyedWhenLoadingFails),
    TEST_CASE(ViewPropertiesAreForTheRootOnly),
    TEST_CASE(CompileOnceInstantiateTwice),
    TEST_CASE(TheRegistry),
    TEST_CASE(DescribeControls),
};

} // namespace

int main()
{
    return RunTests("loader_test", g_Tests);
}
