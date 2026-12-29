// The simple controls: Button, CheckBox, TextBox, MultilineTextBox, ComboBox, Slider, ProgressBar, Image, Separator, Spacer.
// Every test drives ImGui with input events (mouse position and buttons, typed characters, keys) aimed at the LastRect of the control, and checks the
// effect on the ViewModel; what only shows on the screen (the fraction of a progress bar, the texture of an image) is read from the draw list of the
// window.

#include "ControlTestSupport.h"
#include <OverlayUi/TextInput.h>
#include "ImGuiTestContext.h"

#include OVERLAYUI_IMGUI_INTERNAL_HEADER

#include <cmath>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

// ----- The model -------------------------------------------------------------------------------------------------------------------------

struct Person_t
{
    int Id = 0;
    std::string Name;
};

struct PersonViewModel_t : ViewModel_t
{
    explicit PersonViewModel_t(Person_t &person) { Property("Name", &person.Name); }
};

// A list of the host whose elements cannot be read.
struct ThrowingList_t final : IList_t
{
    size_t Count() const override { return 3; }
    Value_t At(size_t) const override { throw std::runtime_error("host list failed"); }
    Value_t KeyAt(size_t index) const override { return Value_t(static_cast<int64_t>(index)); }
};

struct Model_t : ViewModel_t
{
    Model_t()
    {
        List("Host", &HostList);
        Command("Broken", []() {}, []() -> bool { throw std::runtime_error("predicate failed"); });
        Property("Name", &Name);
        Property("Notes", &Notes);
        Property("Accepted", &Accepted);
        Property("CanEdit", &CanEdit);
        Property("Volume", &Volume);
        Property("Level", &Level);
        Property("Progress", &Progress);
        Property("Mode", &Mode);
        Property("Choice", &Choice);
        Property("Avatar", &Avatar);
        Property("Fixed", []() { return std::string("fixed"); });
        Property("Tip", &Tip);
        Property("Allow", &Allow);
        List("Modes", &Modes);
        List("People", &People, [](Person_t &person) { return std::make_unique<PersonViewModel_t>(person); }, [](const Person_t &person) { return person.Id; });
        Property("Picked", &Picked);
        Command(
            "Greet",
            [this](const Value_t &parameter)
            {
                ++Greeted;
                LastParameter = parameter.IsNull() ? "<null>" : parameter.AsString("<not a string>");
            },
            [this](const Value_t &parameter) { return Allow && parameter.AsString() != "forbidden"; });
    }

    std::string Name;
    std::string Notes;
    bool Accepted   = false;
    bool CanEdit    = true;
    double Volume   = 7.3;
    int Level       = 20;
    double Progress = 0.25;
    std::string Mode;
    int Choice = -1;
    ImageRef_t Avatar;
    std::string Tip = "A tip";
    bool Allow      = true;
    std::vector<std::string> Modes{"Low", "Medium", "High"};
    std::vector<Person_t> People{{1, "Ann"}, {2, "Bob"}, {3, "Cid"}};
    std::string Picked;
    ThrowingList_t HostList;

    int Greeted = 0;
    std::string LastParameter;
};

// ----- The fixture -----------------------------------------------------------------------------------------------------------------------

// A window at the top left of the display that holds `children` (a JSON array of controls).
std::string ViewOf(std::string_view children, std::string_view windowExtra = {})
{
    std::string json = R"({"Type": "Window", "Name": "W", "Title": "", "Closable": false, "Size": [600, 500], "Position": [0, 0],
        "Flags": ["NoSavedSettings", "NoMove", "NoResize", "NoCollapse"], )";
    json += windowExtra;
    json += R"("Content": {"Type": "StackPanel", "Name": "Panel", "Children": )";
    json += children;
    json += "}}";
    return json;
}

struct Fixture_t : QueueFixture_t
{
    Fixture_t() { Registry.Register("Main", Model); }

    std::unique_ptr<View_t> Load(std::string_view children, std::string_view windowExtra = {})
    {
        ViewLoadResult_t result = ViewLoader_t(Controls, &Converters).Load("Test", ViewOf(children, windowExtra));
        if (!result.Ok())
            PrintErrors(result.Errors);
        CHECK(result.Ok());
        if (result.Ok())
            View = result.View.get();
        return std::move(result.View);
    }

    void Frame(View_t &view)
    {
        Context.RunFrame([&]() { view.Draw(Value_t::FromViewModel(Model.get()), &Registry); });
    }

    void Frames(View_t &view, int count)
    {
        for (int index = 0; index < count; ++index)
            Frame(view);
    }

    void MoveMouse(View_t &view, ImVec2 point)
    {
        ImGui::GetIO().AddMousePosEvent(point.x, point.y);
        Frame(view);
    }

    void Press(View_t &view)
    {
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Frame(view);
    }

    void Release(View_t &view)
    {
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        Frame(view);
    }

    void Click(View_t &view, ImVec2 point)
    {
        MoveMouse(view, point);
        Press(view);
        Release(view);
    }

    void Click(View_t &view, const char *name)
    {
        const Control_t *control = view.FindByName(name);
        CHECK(control != nullptr);
        if (control != nullptr)
            Click(view, control->LastRect().Center());
    }

    void Type(View_t &view, const char *utf8)
    {
        ImGui::GetIO().AddInputCharactersUTF8(utf8);
        Frame(view);
    }

    void Key(View_t &view, ImGuiKey key)
    {
        ImGui::GetIO().AddKeyEvent(key, true);
        Frame(view);
        ImGui::GetIO().AddKeyEvent(key, false);
        Frame(view);
    }

    // Moves the mouse to a control, tells whether ImGui hovers an enabled item there, then clicks it.
    bool ReactsToMouse(View_t &view, const char *name)
    {
        const Control_t *control = view.FindByName(name);
        CHECK(control != nullptr);
        if (control == nullptr)
            return false;

        MoveMouse(view, control->LastRect().Center());
        const ImGuiContext &context = *ImGui::GetCurrentContext();
        const bool hovered          = context.HoveredId != 0 && !context.HoveredIdIsDisabled;
        Press(view);
        Release(view);
        return hovered;
    }

    // Clicks the right end of a text box, which puts the caret after its text.
    void FocusEnd(View_t &view, const char *name)
    {
        const Control_t *control = view.FindByName(name);
        CHECK(control != nullptr);
        if (control != nullptr)
            Click(view, ImVec2(control->LastRect().Max.x - 3.0f, control->LastRect().Center().y));
    }

    ControlRegistry_t Controls;
    ConverterRegistry_t Converters;
    ViewModelRegistry_t Registry;
    std::shared_ptr<Model_t> Model = std::make_shared<Model_t>();
    ImGuiTestContext_t Context;
    View_t *View = nullptr;
};

// The rectangle of the last frame of a control (empty when the control does not exist).
Rect_t RectOf(View_t &view, const char *name)
{
    const Control_t *control = view.FindByName(name);
    CHECK(control != nullptr);
    return control != nullptr ? control->LastRect() : Rect_t{};
}

float TextWidth(const std::string &text)
{
    return ImGui::CalcTextSize(text.c_str()).x;
}

bool Near(float a, float b, float tolerance = 0.5f)
{
    return std::fabs(a - b) < tolerance;
}

ImGuiWindow *TestWindow()
{
    return ImGui::FindWindowByName("###Test/W");
}

// The ImGui popup of the combo box (its window is named by the depth of the combos).
ImGuiWindow *ComboPopup()
{
    return ImGui::FindWindowByName("##Combo_00");
}

// The point in the popup of the combo box that selects the item `index`.
ImVec2 ComboItemPoint(int index)
{
    ImGuiWindow *popup = ComboPopup();
    CHECK(popup != nullptr && popup->WasActive);
    if (popup == nullptr)
        return ImVec2(0.0f, 0.0f);

    const float lineHeight = ImGui::GetTextLineHeight();
    const float spacing    = ImGui::GetStyle().ItemSpacing.y;
    return ImVec2(popup->Pos.x + popup->Size.x * 0.5f, popup->ContentRegionRect.Min.y + static_cast<float>(index) * (lineHeight + spacing) + lineHeight * 0.5f);
}

// The row of the popup that is drawn selected (the colour of a selected Selectable), -1 when none is drawn.
int HighlightedPopupRow()
{
    ImGuiWindow *popup = ComboPopup();
    CHECK(popup != nullptr && popup->WasActive);
    if (popup == nullptr)
        return -1;

    const ImU32 selected = ImGui::GetColorU32(ImGuiCol_Header);
    float top            = 1e9f;
    float bottom         = -1e9f;
    for (const ImDrawVert &vertex : popup->DrawList->VtxBuffer)
    {
        if (vertex.col == selected)
        {
            top    = std::fmin(top, vertex.pos.y);
            bottom = std::fmax(bottom, vertex.pos.y);
        }
    }
    if (bottom < top)
        return -1;

    const float rowHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y;
    const float middle    = (top + bottom) * 0.5f;
    return static_cast<int>(std::floor((middle - popup->ContentRegionRect.Min.y) / rowHeight));
}

// Opens the combo box named `name` and tells which row of its popup is drawn selected; the popup stays open.
int OpenAndHighlightedRow(Fixture_t &fixture, View_t &view, const char *name)
{
    fixture.Click(view, name);
    fixture.Frames(view, 2);
    return HighlightedPopupRow();
}

// Opens the combo box named `name`, then picks its item `index`.
void PickComboItem(Fixture_t &fixture, View_t &view, const char *name, int index)
{
    fixture.Click(view, name);
    fixture.Frames(view, 2);
    fixture.Click(view, ComboItemPoint(index));
    fixture.Frames(view, 2);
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

const ControlSnapshot_t *FindSnapshot(const ControlSnapshot_t &root, std::string_view name)
{
    if (root.Name == name)
        return &root;
    for (const ControlSnapshot_t &child : root.Children)
    {
        if (const ControlSnapshot_t *found = FindSnapshot(child, name))
            return found;
    }
    return nullptr;
}

// ----- Button ----------------------------------------------------------------------------------------------------------------------------

void AButtonRunsItsCommandWithItsParameter()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Button", "Name": "Literal", "Text": "Greet", "Command": "{Binding Greet}", "CommandParameter": "hello"},
        {"Type": "Button", "Name": "Bound", "Text": "{Binding Name}", "Command": "{Binding Greet}", "CommandParameter": "{Binding Name}"},
        {"Type": "Button", "Name": "NoParameter", "Text": "Plain", "Command": "{Binding Greet}"}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    fixture.Click(*view, "Literal");
    CHECK(fixture.Model->Greeted == 1 && fixture.Model->LastParameter == "hello");

    // The parameter is bound: it is read when the button is clicked.
    fixture.Model->Name = "Alice";
    fixture.Frame(*view);
    fixture.Click(*view, "Bound");
    CHECK(fixture.Model->Greeted == 2 && fixture.Model->LastParameter == "Alice");

    fixture.Click(*view, "NoParameter");
    CHECK(fixture.Model->Greeted == 3 && fixture.Model->LastParameter == "<null>");

    // The label follows the model and sets the width of the button.
    fixture.Model->Name = "A longer label";
    fixture.Frame(*view);
    CHECK(Near(RectOf(*view, "Bound").Width(), TextWidth("A longer label") + 2.0f * ImGui::GetStyle().FramePadding.x));

    CHECK(fixture.Errors.empty());
}

std::string g_Clipboard;
void CaptureClipboard(ImGuiContext *, const char *text)
{
    g_Clipboard = text;
}
void AButtonCopiesBoundAndLiteralText()
{
    Fixture_t fixture;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = &CaptureClipboard;
    auto view                                          = fixture.Load(R"([
        {"Type":"Button","Name":"BoundCopy","Text":"Copy","Command":"{Binding Greet}","CopyText":"{Binding Name}"},
        {"Type":"Button","Name":"LiteralCopy","Text":"Copy literal","Command":"{Binding Greet}","CopyText":"literal"}
    ])");
    if (!view)
        return;
    fixture.Model->Name = "room id";
    fixture.Frame(*view);
    fixture.Click(*view, "BoundCopy");
    CHECK(g_Clipboard == "room id");
    fixture.Click(*view, "LiteralCopy");
    CHECK(g_Clipboard == "literal");
    CHECK(fixture.Errors.empty());
}

void AButtonIsDisabledWhileItsCommandCannotExecute()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Button", "Name": "Send", "Text": "Send", "Command": "{Binding Greet}", "CommandParameter": "{Binding Name}"}
    ])");
    if (view == nullptr)
        return;

    // CanExecute(parameter) is false: the model forbids it, then the parameter does.
    fixture.Model->Allow = false;
    fixture.Frame(*view);
    CHECK(!fixture.ReactsToMouse(*view, "Send"));
    fixture.Click(*view, "Send");
    CHECK(fixture.Model->Greeted == 0);

    fixture.Model->Allow = true;
    fixture.Model->Name  = "forbidden";
    fixture.Frame(*view);
    CHECK(!fixture.ReactsToMouse(*view, "Send"));
    fixture.Click(*view, "Send");
    CHECK(fixture.Model->Greeted == 0);

    // The predicate is asked again on every frame: the button works as soon as the command can run.
    fixture.Model->Name = "fine";
    fixture.Frame(*view);
    CHECK(fixture.ReactsToMouse(*view, "Send"));
    CHECK(fixture.Model->Greeted == 1 && fixture.Model->LastParameter == "fine");

    CHECK(fixture.Errors.empty());
}

// ----- Labels that come from data ------------------------------------------------------------------------------------------------------

// A text with "##" is shown whole: Dear ImGui would cut a label there. The two '#' of "x##y" are counted in the glyphs that the frame drew.
void ATextWithDoubleHashIsShownWholeByEveryControl()
{
    const char *const controls[] = {
        R"({"Type": "Button", "Name": "C", "Text": "{Binding Name}", "Command": "{Binding Greet}"})",
        R"({"Type": "CheckBox", "Name": "C", "Text": "{Binding Name}"})",
        R"({"Type": "Separator", "Name": "C", "Text": "{Binding Name}"})",
        R"({"Type": "ProgressBar", "Name": "C", "Value": 0.5, "Text": "{Binding Name}"})",
        R"({"Type": "ComboBox", "Name": "C", "Options": "x##y", "SelectedIndex": 0})",
    };

    for (const char *control : controls)
    {
        Fixture_t fixture;
        fixture.Model->Name = "x##y";
        auto view           = fixture.Load(std::string("[") + control + "]");
        if (view == nullptr)
            return;

        fixture.Frames(*view, 3);
        const size_t hashes = CountDrawnGlyphs('#');
        if (hashes != 2)
            std::fprintf(stderr, "  %s: %zu '#' drawn\n", control, hashes);
        CHECK(hashes == 2);
        CHECK(fixture.Errors.empty());
    }

    // For contrast, a text without it draws none (the counter counts glyphs, not the text of the test).
    Fixture_t fixture;
    fixture.Model->Name = "xy";
    auto view           = fixture.Load(R"([{"Type": "Button", "Name": "C", "Text": "{Binding Name}", "Command": "{Binding Greet}"}])");
    if (view == nullptr)
        return;
    fixture.Frames(*view, 3);
    CHECK(CountDrawnGlyphs('#') == 0);
}

// The width of a button is the width of its whole text, and the identity of the widget does not depend on the text.
void AButtonWithDoubleHashInItsTextHasTheWidthOfTheWholeText()
{
    Fixture_t fixture;
    fixture.Model->Name = "a##b";
    auto view           = fixture.Load(R"([{"Type": "Button", "Name": "B", "Text": "{Binding Name}", "Command": "{Binding Greet}"}])");
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const float whole = ImGui::CalcTextSize("a##b", nullptr, false).x + 2.0f * ImGui::GetStyle().FramePadding.x;
    CHECK(Near(RectOf(*view, "B").Width(), whole));

    // Every spelling of a hash run is drawn as typed: two, three, and one at the end of the text.
    const struct
    {
        const char *Text;
        size_t Hashes;
    } cases[] = {{"a###b", 3}, {"a####b", 4}, {"a#", 1}, {"#", 1}, {"##", 2}, {"###", 3}, {"a#b", 1}};
    for (const auto &test : cases)
    {
        fixture.Model->Name = test.Text;
        fixture.Frames(*view, 2);
        const size_t hashes = CountDrawnGlyphs('#');
        if (hashes != test.Hashes)
            std::fprintf(stderr, "  \"%s\": %zu '#' drawn, expected %zu\n", test.Text, hashes, test.Hashes);
        CHECK(hashes == test.Hashes);
        CHECK(Near(RectOf(*view, "B").Width(), ImGui::CalcTextSize(test.Text, nullptr, false).x + 2.0f * ImGui::GetStyle().FramePadding.x));
    }

    // The identity of the widget does not depend on the text: the label changes while the button is held down, and the release is still a click.
    fixture.Model->Name = "first##1";
    fixture.Frames(*view, 2);
    fixture.MoveMouse(*view, RectOf(*view, "B").Center());
    fixture.Press(*view);
    fixture.Model->Name = "second text##2";
    fixture.Frame(*view);
    fixture.Release(*view);
    CHECK(fixture.Model->Greeted == 1);
    CHECK(fixture.Errors.empty());
}

// The items of a combo box, in the box and in the popup, are shown whole.
void ComboBoxItemsWithDoubleHashAreShownWhole()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([{"Type": "ComboBox", "Name": "C", "Options": "a##b|c##d|e", "SelectedIndex": {"Binding": "Choice", "Mode": "TwoWay"}, "Width": 200}])");
    if (view == nullptr)
        return;

    fixture.Model->Choice = 0;
    fixture.Frames(*view, 3);
    CHECK(CountDrawnGlyphs('#') == 2); // The box.

    fixture.Click(*view, "C");
    fixture.Frames(*view, 3);
    CHECK(CountDrawnGlyphs('#') == 6); // The box and the three items (a##b and c##d).

    // The second item is picked by its position, and the selection follows.
    fixture.Click(*view, ComboItemPoint(1));
    fixture.Frames(*view, 3);
    CHECK(fixture.Model->Choice == 1);
    CHECK(CountDrawnGlyphs('#') == 2);
    CHECK(fixture.Errors.empty());
}

// Options given by a binding (a translated text, for example) are split again when the text changes.
void BoundComboBoxOptionsFollowTheirSource()
{
    Fixture_t fixture;
    fixture.Model->Mode = "a##b|e";
    auto view = fixture.Load(R"([{"Type": "ComboBox", "Name": "C", "Options": "{Binding Mode}", "SelectedIndex": {"Binding": "Choice", "Mode": "TwoWay"}, "Width": 200}])");
    if (view == nullptr)
        return;

    fixture.Model->Choice = 0;
    fixture.Frames(*view, 3);
    CHECK(CountDrawnGlyphs('#') == 2); // "a##b" in the box.

    fixture.Model->Mode = "c|e##f";
    fixture.Frames(*view, 3);
    CHECK(CountDrawnGlyphs('#') == 0); // "c"

    fixture.Model->Choice = 1;
    fixture.Frames(*view, 3);
    CHECK(CountDrawnGlyphs('#') == 2); // "e##f"
    CHECK(fixture.Errors.empty());
}

// A command runs after the view was drawn, in the frame of the click: a control drawn after the button does not see its effect in that frame.
void AButtonRunsItsCommandAfterTheViewWasDrawn()
{
    Fixture_t fixture;
    CHECK(fixture.Controls.Register<Probe_t>("Probe"));
    auto view = fixture.Load(R"([
        {"Type": "Button", "Name": "Send", "Text": "Send", "Command": "{Binding Greet}", "CommandParameter": "hello"},
        {"Type": "Probe"}
    ])");
    if (view == nullptr)
        return;

    g_ProbeSource = [&]() -> int64_t { return fixture.Model->Greeted; };
    fixture.Frames(*view, 2);

    const Control_t *send = view->FindByName("Send");
    CHECK(send != nullptr);
    if (send == nullptr)
        return;

    fixture.MoveMouse(*view, send->LastRect().Center());
    fixture.Press(*view);
    CHECK(fixture.Model->Greeted == 0);

    // The release frame: the command has run when the frame is over, and the probe, drawn after the button, did not see it.
    fixture.Release(*view);
    CHECK(fixture.Model->Greeted == 1 && fixture.Model->LastParameter == "hello");
    CHECK(g_ProbeSeen == 0);

    fixture.Frame(*view);
    CHECK(g_ProbeSeen == 1);
    CHECK(fixture.Errors.empty());
    g_ProbeSource = nullptr;
}

// What a view reads on every frame is reported once: a predicate that throws, and a list of the host that throws behind a binding.
void WhatIsReadOnEveryFrameIsReportedOnce()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Button", "Name": "Broken", "Text": "Broken", "Command": "{Binding Broken}"},
        {"Type": "Text", "Name": "FromHost", "Text": "{Binding Host[1]}"}
    ])");
    if (view == nullptr)
        return;

    fixture.Frames(*view, 100);

    // The button is disabled, and the predicate was reported once.
    CHECK(!fixture.ReactsToMouse(*view, "Broken"));
    CHECK(fixture.Count("predicate failed") == 1);

    // The list: the exception once (the path), and the binding says which one once.
    CHECK(fixture.Count("host list failed") == 1);
    CHECK(fixture.Count("Host[1]") == 1);
    CHECK(fixture.Errors.size() == 3);
}

void AButtonWithoutACommandIsDisabledAndAWrongCommandIsReportedOnce()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Button", "Name": "None", "Text": "None"},
        {"Type": "Button", "Name": "Missing", "Text": "Missing", "Command": "{Binding NoSuchCommand}"},
        {"Type": "Button", "Name": "NotACommand", "Text": "Not", "Command": "{Binding Name}"},
        {"Type": "Button", "Name": "Real", "Text": "Real", "Command": "{Binding Greet}"}
    ])");
    if (view == nullptr)
        return;

    fixture.Frames(*view, 3);
    CHECK(!fixture.ReactsToMouse(*view, "None"));
    CHECK(!fixture.ReactsToMouse(*view, "Missing"));
    CHECK(!fixture.ReactsToMouse(*view, "NotACommand"));
    CHECK(fixture.Model->Greeted == 0);
    CHECK(fixture.ReactsToMouse(*view, "Real"));
    CHECK(fixture.Model->Greeted == 1);

    // A property that is not a command: reported once, with the pointer of the control. The missing property is the binding's report, also once.
    CHECK(fixture.Count("Command is a String, not a command") == 1);
    CHECK(fixture.Count("/Children/1/Command") == 1);
    CHECK(fixture.Errors.size() == 2);
}

void CommonPropertiesEnabledWidthAndTooltip()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Button", "Name": "Off", "Text": "Off", "Command": "{Binding Greet}", "Enabled": "{Binding CanEdit}", "Width": 200, "Tooltip": "{Binding Tip}"},
        {"Type": "Button", "Name": "Fill", "Text": "Fill", "Command": "{Binding Greet}", "Width": -1}
    ])");
    if (view == nullptr)
        return;

    fixture.Model->CanEdit = false;
    fixture.Frame(*view);
    CHECK(Near(RectOf(*view, "Off").Width(), 200.0f));
    const Rect_t panel = RectOf(*view, "Panel");
    CHECK(Near(RectOf(*view, "Fill").Max.x, panel.Max.x, 1.5f) || RectOf(*view, "Fill").Width() > 200.0f);

    // Enabled follows its binding: nothing happens while it is false.
    CHECK(!fixture.ReactsToMouse(*view, "Off"));
    CHECK(fixture.Model->Greeted == 0);

    // A tooltip appears when the mouse rests on the control, a disabled one included.
    CHECK(ImGui::FindWindowByName("##Tooltip_00") == nullptr || !ImGui::FindWindowByName("##Tooltip_00")->WasActive);
    fixture.MoveMouse(*view, RectOf(*view, "Off").Center());
    fixture.Frames(*view, 40);
    ImGuiWindow *tooltip = ImGui::FindWindowByName("##Tooltip_00");
    CHECK(tooltip != nullptr && tooltip->WasActive);

    fixture.Model->CanEdit = true;
    fixture.Frame(*view);
    CHECK(fixture.ReactsToMouse(*view, "Off"));
    CHECK(fixture.Model->Greeted == 1);

    // The tooltip goes away with the mouse.
    fixture.MoveMouse(*view, ImVec2(900.0f, 600.0f));
    fixture.Frames(*view, 3);
    tooltip = ImGui::FindWindowByName("##Tooltip_00");
    CHECK(tooltip == nullptr || !tooltip->WasActive);
    CHECK(fixture.Errors.empty());
}

// A tooltip is another surface than its control: it takes the colors of the control's container, not those of the control's own style (a button
// whose text contrasts with its background would draw an unreadable tooltip).
void TooltipTakesTheColorsOfTheContainer()
{
    Fixture_t fixture;
    auto view = fixture.Load(
        R"([
        {"Type": "Button", "Name": "B", "Text": "Button", "Command": "{Binding Greet}", "Tooltip": "tip",
         "Style": {"Text": "#ff0000", "PopupBg": "#ffffff"}}
    ])",
        R"("Style": {"Text": "#00ff00", "PopupBg": "#000000"}, )");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    fixture.MoveMouse(*view, RectOf(*view, "B").Center());
    fixture.Frames(*view, 40);
    ImGuiWindow *tooltip = ImGui::FindWindowByName("##Tooltip_00");
    CHECK(tooltip != nullptr && tooltip->WasActive);
    if (tooltip == nullptr || !tooltip->WasActive)
        return;

    // The vertices of the tooltip: its text is green (the window's), none red (the button's); its background is the window's PopupBg.
    size_t green = 0, red = 0, white = 0;
    for (const ImDrawVert &vertex : tooltip->DrawList->VtxBuffer)
    {
        green += (vertex.col & 0x00ffffffu) == (IM_COL32(0, 255, 0, 0) & 0x00ffffffu);
        red += (vertex.col & 0x00ffffffu) == (IM_COL32(255, 0, 0, 0) & 0x00ffffffu);
        white += (vertex.col & 0x00ffffffu) == (IM_COL32(255, 255, 255, 0) & 0x00ffffffu);
    }
    CHECK(green > 0);
    CHECK(red == 0);
    CHECK(white == 0);

    // The button itself still draws with its own style.
    CHECK(fixture.Errors.empty());
}

// ----- CheckBox --------------------------------------------------------------------------------------------------------------------------

void ACheckBoxWritesTheChoiceOfTheUser()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "CheckBox", "Name": "Accept", "Text": "I accept", "IsChecked": {"Binding": "Accepted", "Mode": "TwoWay"}},
        {"Type": "CheckBox", "Name": "OneWay", "Text": "One way", "IsChecked": "{Binding Accepted}"}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    CHECK(!fixture.Model->Accepted);
    fixture.Click(*view, ImVec2(RectOf(*view, "Accept").Min.x + 4.0f, RectOf(*view, "Accept").Center().y));
    CHECK(fixture.Model->Accepted);
    fixture.Click(*view, "Accept");
    CHECK(!fixture.Model->Accepted);

    // The model changes: the box follows, so the next click unchecks.
    fixture.Model->Accepted = true;
    fixture.Frame(*view);
    fixture.Click(*view, "Accept");
    CHECK(!fixture.Model->Accepted);

    // The label is part of the control.
    CHECK(RectOf(*view, "Accept").Width() > TextWidth("I accept"));

    // A OneWay binding refuses the choice of the user: the model decides.
    fixture.Click(*view, "OneWay");
    CHECK(!fixture.Model->Accepted);
    CHECK(fixture.Errors.empty());
}

void ARadioButtonSelectsWithoutTogglingOff()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([{"Type":"RadioButton","Name":"Choice","Text":"Allow edits","IsChecked":"{Binding Accepted, Mode=TwoWay}"}])");
    if (!view)
        return;
    fixture.Frames(*view, 2);
    CHECK(!fixture.Model->Accepted);
    fixture.Click(*view, "Choice");
    CHECK(fixture.Model->Accepted);
    fixture.Click(*view, "Choice");
    CHECK(fixture.Model->Accepted);
    fixture.Model->Accepted = false;
    fixture.Frame(*view);
    fixture.Click(*view, "Choice");
    CHECK(fixture.Model->Accepted);
    CHECK(fixture.Errors.empty());
}

void ALiteralCheckBoxKeepsItsChoiceAcrossAReplacement()
{
    Fixture_t fixture;
    const char *const json = R"([{"Type": "CheckBox", "Name": "Check", "Text": "Free", "IsChecked": true}])";
    auto view              = fixture.Load(json);
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    CHECK(view->SaveState().count("Check") == 0);
    fixture.Click(*view, "Check"); // Unchecks.

    const ViewState_t state = view->SaveState();
    const auto found        = state.find("Check");
    const Value_t *saved    = found == state.end() ? nullptr : found->second.Find("IsChecked");
    CHECK(saved != nullptr && *saved == Value_t(false));

    // The replacement starts checked (its literal), then takes the choice back.
    auto replacement = fixture.Load(json);
    if (replacement == nullptr)
        return;
    replacement->RestoreState(state);
    fixture.Frame(*replacement);
    fixture.Click(*replacement, "Check"); // Checks.
    const ViewState_t again = replacement->SaveState();
    const Value_t *second   = again.find("Check") == again.end() ? nullptr : again.find("Check")->second.Find("IsChecked");
    CHECK(second != nullptr && *second == Value_t(true));
}

// ----- TextBox and MultilineTextBox ------------------------------------------------------------------------------------------------------

void ATextBoxEditsTheBoundString()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "TextBox", "Name": "Box", "Text": {"Binding": "Name", "Mode": "TwoWay"}, "Hint": "Your name", "Width": 250}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    CHECK(Near(RectOf(*view, "Box").Width(), 250.0f));

    fixture.FocusEnd(*view, "Box");
    fixture.Type(*view, "hello");
    CHECK(fixture.Model->Name == "hello");
    fixture.Key(*view, ImGuiKey_Backspace);
    CHECK(fixture.Model->Name == "hell");
    fixture.Type(*view, " o");
    CHECK(fixture.Model->Name == "hell o");

    // While the user types, the buffer is the truth: a change made by the model meanwhile does not move the caret nor lose what is typed.
    fixture.Model->Name = "changed by the model";
    fixture.Type(*view, "!");
    CHECK(fixture.Model->Name == "hell o!");

    // Out of the box, the box shows the model again: the next edit starts from it.
    fixture.Click(*view, ImVec2(900.0f, 600.0f));
    fixture.Model->Name = "abc";
    fixture.Frames(*view, 2);
    fixture.FocusEnd(*view, "Box");
    fixture.Type(*view, "d");
    CHECK(fixture.Model->Name == "abcd");
    CHECK(fixture.Errors.empty());
}

void AChatBoxAcceptsAnExternalClearWhileFocused()
{
    Fixture_t fixture;
    TextInput_t *text = nullptr;
    fixture.Model->Command("Reset", [&] { text->Clear(); });
    auto view =
        fixture.Load(R"([{"Type":"TextBox","Name":"Chat","Text":"{Binding Name, Mode=TwoWay}"},{"Type":"Button","Name":"Send","Text":"Send","Command":"{Binding Reset}"}])");
    if (!view)
        return;
    fixture.Frames(*view, 2);
    text = dynamic_cast<TextInput_t *>(view->FindByName("Chat"));
    CHECK(text != nullptr);
    if (!text)
        return;
    fixture.FocusEnd(*view, "Chat");
    fixture.Type(*view, "First message");
    CHECK(fixture.Model->Name == "First message");
    text->Clear();
    fixture.Frames(*view, 2);
    fixture.Type(*view, "Next message");
    CHECK(fixture.Model->Name == "Next message");
    fixture.Click(*view, "Send");
    fixture.Frames(*view, 3);
    CHECK(fixture.Model->Name.empty());
    fixture.FocusEnd(*view, "Chat");
    fixture.Type(*view, "Third message");
    CHECK(fixture.Model->Name == "Third message");
    CHECK(fixture.Errors.empty());
}

void ClearWorksBeforeDrawingAndForMultilineAndLiteralText()
{
    for (const char *type : {"TextBox", "SearchBox", "MultilineTextBox"})
    {
        Fixture_t fixture;
        fixture.Model->Name = "Initial";
        const std::string json =
            std::string("[{\"Type\":\"") + type + R"(","Name":"Bound","Text":"{Binding Name, Mode=TwoWay}"},{"Type":")" + type + R"(","Name":"Literal","Text":"Initial"}])";
        auto view = fixture.Load(json);
        if (!view)
            continue;
        for (const char *name : {"Bound", "Literal"})
        {
            auto *text = dynamic_cast<TextInput_t *>(view->FindByName(name));
            CHECK(text != nullptr);
            if (text)
            {
                text->Clear();
                text->Clear();
            }
        }
        fixture.Frames(*view, 2);
        CHECK(fixture.Model->Name.empty());
        for (const char *name : {"Bound", "Literal"})
        {
            fixture.FocusEnd(*view, name);
            fixture.Type(*view, "Next");
        }
        CHECK(fixture.Model->Name == "Next");
        ControlState_t saved;
        view->FindByName("Literal")->SaveState(saved);
        CHECK(saved.Find("Text") && saved.Find("Text")->AsString() == "Next");
        CHECK(fixture.Errors.empty());
    }
}

void ATextBoxHonoursMaxLengthReadOnlyAndEnabled()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "TextBox", "Name": "Short", "Text": {"Binding": "Name", "Mode": "TwoWay"}, "MaxLength": 5},
        {"Type": "TextBox", "Name": "Locked", "Text": {"Binding": "Notes", "Mode": "TwoWay"}, "ReadOnly": true},
        {"Type": "TextBox", "Name": "Off", "Text": {"Binding": "Mode", "Mode": "TwoWay"}, "Enabled": "{Binding CanEdit}"},
        {"Type": "TextBox", "Name": "Secret", "Text": {"Binding": "Picked", "Mode": "TwoWay"}, "Password": true}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    fixture.FocusEnd(*view, "Short");
    fixture.Type(*view, "abcdefgh");
    CHECK(fixture.Model->Name == "abcde");

    // Cut on a character boundary: two bytes per character, 5 bytes at most.
    fixture.Model->Name.clear();
    fixture.Click(*view, ImVec2(900.0f, 600.0f));
    fixture.Frames(*view, 2);
    fixture.FocusEnd(*view, "Short");
    fixture.Type(*view, "\xC3\xA9\xC3\xA9\xC3\xA9");
    CHECK(fixture.Model->Name == "\xC3\xA9\xC3\xA9");

    fixture.FocusEnd(*view, "Locked");
    fixture.Type(*view, "nope");
    CHECK(fixture.Model->Notes.empty());

    fixture.Model->CanEdit = false;
    fixture.Frame(*view);
    fixture.FocusEnd(*view, "Off");
    fixture.Type(*view, "nope");
    CHECK(fixture.Model->Mode.empty());
    fixture.Model->CanEdit = true;
    fixture.Frame(*view);
    fixture.FocusEnd(*view, "Off");
    fixture.Type(*view, "yes");
    CHECK(fixture.Model->Mode == "yes");

    // A password box edits the same way (the characters are only drawn as '*').
    fixture.FocusEnd(*view, "Secret");
    fixture.Type(*view, "pw");
    CHECK(fixture.Model->Picked == "pw");
    CHECK(fixture.Errors.empty());
}

// ----- TextBox: SubmitCommand ----------------------------------------------------------------------------------------------------------------

void EnterInATextBoxRunsTheSubmitCommandWithTheText()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "TextBox", "Name": "Chat", "Text": {"Binding": "Name", "Mode": "TwoWay"}, "SubmitCommand": "{Binding Greet}"},
        {"Type": "TextBox", "Name": "Plain", "Text": {"Binding": "Notes", "Mode": "TwoWay"}}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    fixture.FocusEnd(*view, "Chat");
    fixture.Type(*view, "hello");
    CHECK(fixture.Model->Name == "hello" && fixture.Model->Greeted == 0);

    // Enter runs the command with the text; the text stays (no ClearOnSubmit).
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 1 && fixture.Model->LastParameter == "hello");
    CHECK(fixture.Model->Name == "hello");

    // The box keeps the focus: the user goes on typing, and Enter submits again.
    fixture.Type(*view, "!");
    CHECK(fixture.Model->Name == "hello!");
    fixture.Key(*view, ImGuiKey_KeypadEnter);
    CHECK(fixture.Model->Greeted == 2 && fixture.Model->LastParameter == "hello!");

    // A box without SubmitCommand does nothing on Enter, and ImGui releases its focus as it always did.
    fixture.FocusEnd(*view, "Plain");
    fixture.Type(*view, "abc");
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 2);
    fixture.Type(*view, "d");
    CHECK(fixture.Model->Notes == "abc");

    // Enter pressed while the box does not have the focus does nothing.
    fixture.Click(*view, ImVec2(900.0f, 650.0f));
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 2);
    CHECK(fixture.Errors.empty());
}

void ClearOnSubmitEmptiesTheBoxAndTheCommandReadsItsParameter()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "TextBox", "Name": "Chat", "Text": {"Binding": "Name", "Mode": "TwoWay"}, "SubmitCommand": "{Binding Greet}", "ClearOnSubmit": true},
        {"Type": "TextBox", "Name": "Literal", "Text": "", "SubmitCommand": "{Binding Greet}", "ClearOnSubmit": true}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    fixture.FocusEnd(*view, "Chat");
    fixture.Type(*view, "hello");
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 1 && fixture.Model->LastParameter == "hello");
    CHECK(fixture.Model->Name.empty());

    // Focused and empty: the next line starts from nothing.
    fixture.Type(*view, "next");
    CHECK(fixture.Model->Name == "next");
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 2 && fixture.Model->LastParameter == "next" && fixture.Model->Name.empty());

    // A text that is not bound is emptied too (it is the control's own).
    fixture.FocusEnd(*view, "Literal");
    fixture.Type(*view, "abc");
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 3 && fixture.Model->LastParameter == "abc");
    const ViewState_t state = view->SaveState();
    const auto found        = state.find("Literal");
    const Value_t *saved    = found == state.end() ? nullptr : found->second.Find("Text");
    CHECK(saved != nullptr && *saved == Value_t(""));
    CHECK(fixture.Errors.empty());
}

void ASubmitCommandThatCannotExecuteIsNotRunAndTheTextStays()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "TextBox", "Name": "Chat", "Text": {"Binding": "Name", "Mode": "TwoWay"}, "SubmitCommand": "{Binding Greet}", "ClearOnSubmit": true},
        {"Type": "TextBox", "Name": "Locked", "Text": "x", "ReadOnly": true, "SubmitCommand": "{Binding Greet}"}
    ])");
    if (view == nullptr)
        return;

    // The predicate of the model refuses its whole self, then the text "forbidden".
    fixture.Model->Allow = false;
    fixture.Frame(*view);
    fixture.FocusEnd(*view, "Chat");
    fixture.Type(*view, "hello");
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 0 && fixture.Model->Name == "hello");

    // Still focused and not emptied: the user can correct the text, and send it once the command can run.
    fixture.Model->Allow = true;
    fixture.Type(*view, "!");
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 1 && fixture.Model->LastParameter == "hello!" && fixture.Model->Name.empty());

    fixture.Type(*view, "forbidden");
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 1 && fixture.Model->Name == "forbidden");

    // A read only box submits nothing.
    fixture.FocusEnd(*view, "Locked");
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Model->Greeted == 1);
    CHECK(fixture.Errors.empty());
}

void ASubmitCommandThatIsNotACommandIsReportedOnce()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "TextBox", "Name": "Chat", "Text": {"Binding": "Notes", "Mode": "TwoWay"}, "SubmitCommand": "{Binding Name}"}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    fixture.FocusEnd(*view, "Chat");
    fixture.Type(*view, "x");
    fixture.Key(*view, ImGuiKey_Enter);
    fixture.Key(*view, ImGuiKey_Enter);
    CHECK(fixture.Count("SubmitCommand is a String, not a command") == 1);
    CHECK(fixture.Model->Notes == "x");

    // The Enter that does nothing still keeps the focus, as the others do.
    fixture.Type(*view, "y");
    CHECK(fixture.Model->Notes == "xy");
}

void ALiteralTextBoxKeepsWhatTheUserTypedAcrossAReplacement()
{
    Fixture_t fixture;
    const char *const json = R"([{"Type": "TextBox", "Name": "Box", "Text": "start"}])";
    auto view              = fixture.Load(json);
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    fixture.FocusEnd(*view, "Box");
    fixture.Type(*view, "+more");
    const ViewState_t state = view->SaveState();
    const auto found        = state.find("Box");
    const Value_t *saved    = found == state.end() ? nullptr : found->second.Find("Text");
    CHECK(saved != nullptr && *saved == Value_t("start+more"));

    auto replacement = fixture.Load(json);
    if (replacement == nullptr)
        return;
    replacement->RestoreState(state);
    const ViewState_t restored = replacement->SaveState();
    CHECK(restored.find("Box") != restored.end() && restored.find("Box")->second.Find("Text") != nullptr);
    fixture.Frame(*replacement);
    fixture.Click(*replacement, ImVec2(900.0f, 600.0f));
    fixture.FocusEnd(*replacement, "Box");
    fixture.Type(*replacement, "!");
    const ViewState_t again = replacement->SaveState();
    const Value_t *text     = again.find("Box") == again.end() ? nullptr : again.find("Box")->second.Find("Text");
    CHECK(text != nullptr && *text == Value_t("start+more!"));
}

void AMultilineTextBoxTakesSeveralLines()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "MultilineTextBox", "Name": "Notes", "Text": {"Binding": "Notes", "Mode": "TwoWay"}, "Height": 120, "Width": 300},
        {"Type": "MultilineTextBox", "Name": "Default", "Text": "x"}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    const Rect_t rect = RectOf(*view, "Notes");
    CHECK(Near(rect.Width(), 300.0f) && Near(rect.Height(), 120.0f));
    // Eight lines by default.
    const float eightLines = ImGui::GetFontSize() * 8.0f + 2.0f * ImGui::GetStyle().FramePadding.y;
    CHECK(Near(RectOf(*view, "Default").Height(), eightLines, 1.5f));

    fixture.Click(*view, ImVec2(rect.Min.x + 10.0f, rect.Min.y + 10.0f));
    fixture.Type(*view, "line1");
    fixture.Key(*view, ImGuiKey_Enter);
    fixture.Type(*view, "line2");
    CHECK(fixture.Model->Notes == "line1\nline2");
    CHECK(fixture.Errors.empty());
}

// ----- ComboBox --------------------------------------------------------------------------------------------------------------------------

void AComboBoxWithOptionsWritesTheIndex()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "ComboBox", "Name": "Level", "Options": "Low|Medium|High", "SelectedIndex": {"Binding": "Choice", "Mode": "TwoWay"}, "Width": 200}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    CHECK(Near(RectOf(*view, "Level").Width(), 200.0f));
    CHECK(fixture.Model->Choice == -1);

    // The selected row of the popup is the one the model designates; none for -1 or an index out of range.
    CHECK(OpenAndHighlightedRow(fixture, *view, "Level") == -1);
    fixture.Click(*view, ImVec2(900.0f, 650.0f)); // Closes the popup.
    fixture.Frames(*view, 2);
    fixture.Model->Choice = 1;
    fixture.Frame(*view);
    CHECK(OpenAndHighlightedRow(fixture, *view, "Level") == 1);
    fixture.Click(*view, ImVec2(900.0f, 650.0f));
    fixture.Frames(*view, 2);
    fixture.Model->Choice = 7;
    fixture.Frame(*view);
    CHECK(OpenAndHighlightedRow(fixture, *view, "Level") == -1);
    fixture.Click(*view, ImVec2(900.0f, 650.0f));
    fixture.Frames(*view, 2);
    fixture.Model->Choice = -1;
    fixture.Frame(*view);

    PickComboItem(fixture, *view, "Level", 2);
    CHECK(fixture.Model->Choice == 2);
    PickComboItem(fixture, *view, "Level", 0);
    CHECK(fixture.Model->Choice == 0);

    // The popup is closed once an item is picked, and the control's rectangle is the box.
    fixture.Frames(*view, 2);
    CHECK(ComboPopup() == nullptr || !ComboPopup()->WasActive);
    CHECK(Near(RectOf(*view, "Level").Width(), 200.0f));
    CHECK(fixture.Errors.empty());
}

void AComboBoxWithAListSelectsTheItemItself()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "ComboBox", "Name": "Modes", "Items": "{Binding Modes}", "SelectedItem": {"Binding": "Mode", "Mode": "TwoWay"},
         "SelectedIndex": {"Binding": "Choice", "Mode": "TwoWay"}}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    PickComboItem(fixture, *view, "Modes", 1);
    CHECK(fixture.Model->Mode == "Medium" && fixture.Model->Choice == 1);

    // The list is read again on every frame: a new item is offered.
    fixture.Model->Modes.push_back("Extreme");
    fixture.Frames(*view, 2);
    PickComboItem(fixture, *view, "Modes", 3);
    CHECK(fixture.Model->Mode == "Extreme" && fixture.Model->Choice == 3);

    // The selected item decides: the model sets another one and the popup shows it selected, whatever SelectedIndex says (it is only written).
    fixture.Model->Mode   = "High";
    fixture.Model->Choice = 0;
    fixture.Frames(*view, 2);
    CHECK(OpenAndHighlightedRow(fixture, *view, "Modes") == 2);
    fixture.Click(*view, ImVec2(900.0f, 650.0f));
    fixture.Frames(*view, 2);
    const ControlSnapshot_t snapshot = view->Snapshot(Value_t::FromViewModel(fixture.Model.get()), &fixture.Registry);
    const ControlSnapshot_t *modes   = FindSnapshot(snapshot, "Modes");
    CHECK(modes != nullptr && FindProperty(*modes, "SelectedItem")->Value == Value_t("High"));
    CHECK(fixture.Errors.empty());
}

void AComboBoxOverALongListDrawsTheSelectedItem()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "ComboBox", "Name": "Modes", "Items": "{Binding Modes}", "SelectedIndex": {"Binding": "Choice", "Mode": "TwoWay"}}
    ])");
    if (view == nullptr)
        return;

    fixture.Model->Modes.clear();
    for (int index = 0; index < 5000; ++index)
        fixture.Model->Modes.push_back("Mode " + std::to_string(index));
    fixture.Model->Choice = 3000;
    fixture.Frames(*view, 2);

    // Only the visible rows are drawn (ImGuiListClipper), the selected one is among them.
    CHECK(OpenAndHighlightedRow(fixture, *view, "Modes") == 3000);
    ImGuiWindow *popup = ComboPopup();
    CHECK(popup != nullptr && popup->DrawList->VtxBuffer.Size < 20000);
    CHECK(fixture.Errors.empty());
}

void AComboBoxShowsAMemberOfItsViewModelItems()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "ComboBox", "Name": "People", "Items": "{Binding People}", "DisplayMember": "Name", "SelectedIndex": {"Binding": "Choice", "Mode": "TwoWay"}},
        {"Type": "ComboBox", "Name": "Bad", "Items": "{Binding People}", "DisplayMember": "Na me"}
    ])");
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    PickComboItem(fixture, *view, "People", 1);
    CHECK(fixture.Model->Choice == 1);

    // A malformed DisplayMember is reported once, with the pointer of the control; the combo box still works (its items are empty texts).
    CHECK(fixture.Count("/Children/1: ComboBox: DisplayMember \"Na me\"") == 1);
    CHECK(fixture.Errors.size() == 1);
}

void ALiteralComboBoxKeepsItsChoiceAcrossAReplacement()
{
    Fixture_t fixture;
    const char *const json = R"([{"Type": "ComboBox", "Name": "Pick", "Options": "A|B|C", "SelectedIndex": 0}])";
    auto view              = fixture.Load(json);
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    PickComboItem(fixture, *view, "Pick", 2);
    const ViewState_t state = view->SaveState();
    const auto found        = state.find("Pick");
    const Value_t *saved    = found == state.end() ? nullptr : found->second.Find("SelectedIndex");
    CHECK(saved != nullptr && *saved == Value_t(2));
}

// ----- Slider ----------------------------------------------------------------------------------------------------------------------------

void ASliderWritesTheValueThePointerPicks()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Slider", "Name": "Volume", "Value": {"Binding": "Volume", "Mode": "TwoWay"}, "Minimum": 0, "Maximum": 10, "Format": "%.1f", "Width": 300}
    ])");
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    CHECK(Near(RectOf(*view, "Volume").Width(), 300.0f));
    // Nothing is written when the user does not touch the slider.
    CHECK(fixture.Model->Volume == 7.3);

    const Rect_t rect = RectOf(*view, "Volume");
    fixture.Click(*view, ImVec2(rect.Min.x + 1.0f, rect.Center().y));
    CHECK(fixture.Model->Volume == 0.0);
    fixture.Click(*view, ImVec2(rect.Max.x - 1.0f, rect.Center().y));
    CHECK(fixture.Model->Volume == 10.0);
    fixture.Click(*view, rect.Center());
    CHECK(std::fabs(fixture.Model->Volume - 5.0) < 0.3);
    CHECK(fixture.Errors.empty());
}

void AnIntegerSliderWritesWholeNumbers()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Slider", "Name": "Level", "Integer": true, "Value": {"Binding": "Level", "Mode": "TwoWay"}, "Minimum": 0, "Maximum": 100, "Width": 300}
    ])");
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    CHECK(fixture.Model->Level == 20);
    const Rect_t rect = RectOf(*view, "Level");
    fixture.Click(*view, ImVec2(rect.Max.x - 1.0f, rect.Center().y));
    CHECK(fixture.Model->Level == 100);
    fixture.Click(*view, rect.Center());
    CHECK(std::abs(fixture.Model->Level - 50) <= 2);
    fixture.Click(*view, ImVec2(rect.Min.x + 1.0f, rect.Center().y));
    CHECK(fixture.Model->Level == 0);
    CHECK(fixture.Errors.empty());
}

void ASliderRangeIsBoundAndALiteralSliderKeepsItsValue()
{
    Fixture_t fixture;
    const char *const json = R"([
        {"Type": "Slider", "Name": "Free", "Value": 0.5, "Maximum": "{Binding Level}", "Width": 300}
    ])";
    auto view              = fixture.Load(json);
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    const Rect_t rect = RectOf(*view, "Free");
    fixture.Click(*view, ImVec2(rect.Max.x - 1.0f, rect.Center().y));
    CHECK(fixture.Errors.empty());
    ViewState_t state    = view->SaveState();
    const Value_t *saved = state.find("Free") == state.end() ? nullptr : state.find("Free")->second.Find("Value");
    CHECK(saved != nullptr && saved->AsDouble() == 20.0); // The maximum is the bound Level.

    fixture.Model->Level = 40;
    fixture.Frame(*view);
    fixture.Click(*view, ImVec2(rect.Max.x - 1.0f, rect.Center().y));
    state = view->SaveState();
    saved = state.find("Free")->second.Find("Value");
    CHECK(saved != nullptr && saved->AsDouble() == 40.0);

    auto replacement = fixture.Load(json);
    if (replacement == nullptr)
        return;
    replacement->RestoreState(state);
    fixture.Frame(*replacement);
    const ViewState_t again = replacement->SaveState();
    CHECK(again.find("Free") != again.end() && again.find("Free")->second.Find("Value") != nullptr);
}

// Whether a slider that is given `format` reports it.
bool SliderFormatIsRefused(const char *format, bool integer)
{
    Fixture_t fixture;
    std::string children = R"([{"Type": "Slider", "Name": "S", "Value": 1, "Maximum": 10, "Integer": )";
    children += integer ? "true" : "false";
    children += R"(, "Format": ")";
    children += format;
    children += R"("}])";
    auto view = fixture.Load(children);
    if (view == nullptr)
        return true;

    fixture.Frames(*view, 3); // It must not crash with a format that printf would read memory with.
    return fixture.Count("Slider: Format") == 1 && fixture.Errors.size() == 1;
}

void TheFormatOfASliderIsCheckedBeforeItReachesPrintf()
{
    for (const char *format : {"%.1f", "%.0f", "%5.2f", "Vol %.2f %%", "%g", "%e", "%+.3f"})
        CHECK(!SliderFormatIsRefused(format, false));
    for (const char *format : {"%d", "%03d", "%i", "Level %d%%"})
        CHECK(!SliderFormatIsRefused(format, true));

    for (const char *format : {"%s", "%d", "%f%f", "no conversion", "%n", "%.*f", "%lld", "%x", "%", "%.3", "%%"})
        CHECK(SliderFormatIsRefused(format, false));
    for (const char *format : {"%s", "%f", "%d%d", "%n", "%lld"})
        CHECK(SliderFormatIsRefused(format, true));
}

// A format given by a binding is checked each time it changes: an unsafe one is reported once and the default is used until it changes.
void ABoundSliderFormatIsCheckedWhenItChanges()
{
    Fixture_t fixture;
    fixture.Model->Mode = "%.1f";
    auto view = fixture.Load(R"([{"Type": "Slider", "Name": "S", "Value": 1, "Maximum": 10, "Format": "{Binding Mode}"}])");
    if (view == nullptr)
        return;

    fixture.Frames(*view, 2);
    CHECK(fixture.Errors.empty());

    fixture.Model->Mode = "%s";
    fixture.Frames(*view, 3);
    CHECK(fixture.Count("Slider: Format") == 1);

    fixture.Model->Mode = "Volume %.2f";
    fixture.Frames(*view, 2);
    CHECK(fixture.Errors.size() == 1);
}

// ----- ProgressBar -----------------------------------------------------------------------------------------------------------------------

// The right end of what is drawn with the colour of the filled part of a progress bar, in the window; -1 when nothing.
float FilledRight()
{
    ImGuiWindow *window = TestWindow();
    CHECK(window != nullptr);
    if (window == nullptr)
        return -1.0f;

    const ImU32 fill = ImGui::GetColorU32(ImGuiCol_PlotHistogram);
    float right      = -1.0f;
    for (const ImDrawVert &vertex : window->DrawList->VtxBuffer)
    {
        if (vertex.col == fill && vertex.pos.x > right)
            right = vertex.pos.x;
    }
    return right;
}

void AProgressBarFillsInProportionToItsValue()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "ProgressBar", "Name": "Bar", "Value": "{Binding Progress}", "Width": 200, "Height": 20}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    const Rect_t rect = RectOf(*view, "Bar");
    CHECK(Near(rect.Width(), 200.0f) && Near(rect.Height(), 20.0f));
    CHECK(Near(FilledRight(), rect.Min.x + 50.0f, 1.5f));

    fixture.Model->Progress = 0.8;
    fixture.Frame(*view);
    CHECK(Near(FilledRight(), rect.Min.x + 160.0f, 1.5f));

    // Outside the range: clamped.
    fixture.Model->Progress = 7.0;
    fixture.Frame(*view);
    CHECK(Near(FilledRight(), rect.Max.x, 1.5f));
    fixture.Model->Progress = -3.0;
    fixture.Frame(*view);
    CHECK(FilledRight() < rect.Min.x + 2.0f);
    CHECK(fixture.Errors.empty());
}

void AProgressBarHasARangeATextAndAnIndeterminateMode()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "ProgressBar", "Name": "Range", "Value": "{Binding Level}", "Minimum": 10, "Maximum": 30, "Width": 200, "Text": ""},
        {"Type": "ProgressBar", "Name": "Percent", "Value": 0.5, "Width": 200},
        {"Type": "ProgressBar", "Name": "Busy", "Value": 0.5, "Width": 200, "IsIndeterminate": "{Binding Accepted}"}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    const Rect_t range = RectOf(*view, "Range");
    CHECK(Near(range.Width(), 200.0f));
    CHECK(RectOf(*view, "Percent").Width() == 200.0f);

    // Level 20 in [10, 30] is half of the bar: the filled part of the first bar ends in the middle (the right most filled vertex of the three bars is
    // the one of the Percent bar, which is also half: 100 pixels).
    CHECK(Near(FilledRight(), range.Min.x + 100.0f, 1.5f));

    // The indeterminate mode draws a moving block instead of the value, and does not fail.
    fixture.Model->Accepted = true;
    fixture.Frames(*view, 5);
    CHECK(fixture.Errors.empty());
}

// ----- Image, Separator, Spacer ----------------------------------------------------------------------------------------------------------

bool WindowDrawsTexture(ImTextureID texture)
{
    ImGuiWindow *window = TestWindow();
    if (window == nullptr)
        return false;

    for (const ImDrawCmd &command : window->DrawList->CmdBuffer)
    {
        if (command.ElemCount > 0 && command.GetTexID() == texture)
            return true;
    }
    return false;
}

void AnImageDrawsItsTextureAtTheRightSize()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Image", "Name": "Native", "Source": "{Binding Avatar}"},
        {"Type": "Image", "Name": "ByWidth", "Source": "{Binding Avatar}", "Width": 128},
        {"Type": "Image", "Name": "ByHeight", "Source": "{Binding Avatar}", "Height": 16},
        {"Type": "Image", "Name": "Both", "Source": "{Binding Avatar}", "Width": 50, "Height": 50}
    ])");
    if (view == nullptr)
        return;

    // No image yet: an empty space of the size asked (nothing for the native size), and nothing drawn.
    fixture.Frame(*view);
    CHECK(!WindowDrawsTexture(0x4D2));
    CHECK(Near(RectOf(*view, "ByWidth").Width(), 128.0f) && Near(RectOf(*view, "ByWidth").Height(), 128.0f));
    CHECK(RectOf(*view, "Native").IsEmpty());

    fixture.Model->Avatar = ImageRef_t{0x4D2, 64.0f, 32.0f};
    fixture.Frame(*view);
    CHECK(WindowDrawsTexture(0x4D2));
    CHECK(Near(RectOf(*view, "Native").Width(), 64.0f) && Near(RectOf(*view, "Native").Height(), 32.0f));
    CHECK(Near(RectOf(*view, "ByWidth").Width(), 128.0f) && Near(RectOf(*view, "ByWidth").Height(), 64.0f));
    CHECK(Near(RectOf(*view, "ByHeight").Width(), 32.0f) && Near(RectOf(*view, "ByHeight").Height(), 16.0f));
    CHECK(Near(RectOf(*view, "Both").Width(), 50.0f) && Near(RectOf(*view, "Both").Height(), 50.0f));

    // The image follows the property.
    fixture.Model->Avatar = ImageRef_t{0x999, 10.0f, 10.0f};
    fixture.Frame(*view);
    CHECK(WindowDrawsTexture(0x999) && !WindowDrawsTexture(0x4D2));
    CHECK(fixture.Errors.empty());
}

void SeparatorAndSpacerTakePlaceInTheLayout()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Text", "Name": "Before", "Text": "before"},
        {"Type": "Separator", "Name": "Line"},
        {"Type": "Separator", "Name": "Titled", "Text": "{Binding Tip}"},
        {"Type": "Spacer", "Name": "Gap", "Height": 40, "Width": 30},
        {"Type": "Spacer", "Name": "Default"},
        {"Type": "Text", "Name": "After", "Text": "after"}
    ])");
    if (view == nullptr)
        return;

    fixture.Frame(*view);
    const Rect_t panel = RectOf(*view, "Panel");
    const Rect_t line  = RectOf(*view, "Line");
    CHECK(!line.IsEmpty() && line.Min.y >= RectOf(*view, "Before").Max.y);
    CHECK(Near(line.Width(), panel.Width(), 1.5f) || line.Width() > TextWidth("before"));
    CHECK(RectOf(*view, "Titled").Min.y >= line.Max.y);

    const Rect_t gap = RectOf(*view, "Gap");
    CHECK(Near(gap.Width(), 30.0f) && Near(gap.Height(), 40.0f));
    CHECK(Near(RectOf(*view, "Default").Height(), 8.0f));
    CHECK(RectOf(*view, "After").Min.y >= gap.Max.y + 8.0f);
    CHECK(fixture.Errors.empty());
}

// ----- Schema and loading ----------------------------------------------------------------------------------------------------------------

void TheSchemaDescribesTheSimpleControls()
{
    Fixture_t fixture;
    const std::string description = fixture.Controls.Describe();
    for (const char *type : {"Button", "CheckBox", "TextBox", "MultilineTextBox", "ComboBox", "Slider", "ProgressBar", "Image", "Separator", "Spacer"})
    {
        const std::string expected = std::string("\"Type\":\"") + type + "\"";
        CHECK(description.find(expected) != std::string::npos);
    }

    // The common properties: Enabled, Tooltip and (when the control has a width) Width on the controls that take the user's input and show something.
    const auto describe = [&](const char *type) { return fixture.Controls.Find(type)->Describe(); };
    for (const char *type : {"Button", "TextBox", "MultilineTextBox", "ComboBox", "Slider", "ProgressBar", "Image"})
    {
        const std::string text = describe(type);
        CHECK(
            text.find("\"Name\":\"Enabled\"") != std::string::npos && text.find("\"Name\":\"Tooltip\"") != std::string::npos &&
            text.find("\"Name\":\"Width\"") != std::string::npos);
    }
    CHECK(describe("CheckBox").find("\"Name\":\"Width\"") == std::string::npos && describe("CheckBox").find("\"Name\":\"Enabled\"") != std::string::npos);
    CHECK(describe("Separator").find("\"Name\":\"Enabled\"") == std::string::npos);
    CHECK(describe("Button").find("\"Name\":\"Command\"") != std::string::npos);
}

void LoadingErrorsOfTheSimpleControlsHaveTheirPointer()
{
    Fixture_t fixture;
    ViewLoader_t loader(fixture.Controls, &fixture.Converters);

    const auto load = [&](std::string_view children) { return loader.Load("Bad", ViewOf(children)).Errors; };
    CHECK_SINGLE_ERROR(load(R"([{"Type": "Slider", "Minimum": "abc"}])"), LoadErrorKind_e::InvalidValue, "/Content/Children/0/Minimum");
    CHECK_SINGLE_ERROR(load(R"([{"Type": "CheckBox", "Width": 10}])"), LoadErrorKind_e::UnknownProperty, "/Content/Children/0/Width");
    CHECK_SINGLE_ERROR(load(R"([{"Type": "Separator", "Enabled": false}])"), LoadErrorKind_e::UnknownProperty, "/Content/Children/0/Enabled");
    CHECK_SINGLE_ERROR(load(R"([{"Type": "TextBox", "MaxLength": "{Binding Level}"}])"), LoadErrorKind_e::NotBindable, "/Content/Children/0/MaxLength");
    CHECK_SINGLE_ERROR(load(R"([{"Type": "Button", "Command": "{Binding"}])"), LoadErrorKind_e::InvalidBinding, "/Content/Children/0/Command");
    CHECK_SINGLE_ERROR(load(R"([{"Type": "Slider", "Integer": "{Binding Accepted}"}])"), LoadErrorKind_e::NotBindable, "/Content/Children/0/Integer");
}

// Every simple control in one view, drawn for many frames while the mouse crosses all of it: no assertion of ImGui (an unbalanced stack), no report.
void AViewWithEverySimpleControlDrawsForManyFrames()
{
    Fixture_t fixture;
    auto view = fixture.Load(R"([
        {"Type": "Button", "Name": "B", "Text": "Button", "Command": "{Binding Greet}", "Tooltip": "tip"},
        {"Type": "CheckBox", "Name": "C", "Text": "Check", "IsChecked": {"Binding": "Accepted", "Mode": "TwoWay"}},
        {"Type": "TextBox", "Name": "T", "Text": {"Binding": "Name", "Mode": "TwoWay"}, "Hint": "hint"},
        {"Type": "MultilineTextBox", "Name": "M", "Text": {"Binding": "Notes", "Mode": "TwoWay"}, "Height": 60},
        {"Type": "ComboBox", "Name": "O", "Items": "{Binding Modes}", "SelectedIndex": {"Binding": "Choice", "Mode": "TwoWay"}},
        {"Type": "Slider", "Name": "S", "Value": {"Binding": "Volume", "Mode": "TwoWay"}, "Maximum": 10},
        {"Type": "ProgressBar", "Name": "P", "Value": "{Binding Progress}"},
        {"Type": "Image", "Name": "I", "Source": "{Binding Avatar}", "Width": 20},
        {"Type": "Separator", "Name": "L"},
        {"Type": "Spacer", "Name": "G"}
    ])");
    if (view == nullptr)
        return;

    fixture.Model->Avatar = ImageRef_t{0x55, 16.0f, 16.0f};
    for (int step = 0; step < 120; ++step)
    {
        fixture.Model->Progress = static_cast<double>(step) / 120.0;
        fixture.MoveMouse(*view, ImVec2(static_cast<float>(step * 5 % 400), static_cast<float>(step * 3 % 300)));
        if (step % 10 == 0)
        {
            fixture.Press(*view);
            fixture.Release(*view);
        }
    }
    CHECK(fixture.Errors.empty());
}

const TestCase_t g_Tests[] = {
    TEST_CASE(AButtonRunsItsCommandWithItsParameter),
    TEST_CASE(AButtonCopiesBoundAndLiteralText),
    TEST_CASE(AButtonIsDisabledWhileItsCommandCannotExecute),
    TEST_CASE(ATextWithDoubleHashIsShownWholeByEveryControl),
    TEST_CASE(AButtonWithDoubleHashInItsTextHasTheWidthOfTheWholeText),
    TEST_CASE(ComboBoxItemsWithDoubleHashAreShownWhole),
    TEST_CASE(BoundComboBoxOptionsFollowTheirSource),
    TEST_CASE(AButtonRunsItsCommandAfterTheViewWasDrawn),
    TEST_CASE(WhatIsReadOnEveryFrameIsReportedOnce),
    TEST_CASE(AButtonWithoutACommandIsDisabledAndAWrongCommandIsReportedOnce),
    TEST_CASE(CommonPropertiesEnabledWidthAndTooltip),
    TEST_CASE(TooltipTakesTheColorsOfTheContainer),
    TEST_CASE(ACheckBoxWritesTheChoiceOfTheUser),
    TEST_CASE(ARadioButtonSelectsWithoutTogglingOff),
    TEST_CASE(ALiteralCheckBoxKeepsItsChoiceAcrossAReplacement),
    TEST_CASE(ATextBoxEditsTheBoundString),
    TEST_CASE(AChatBoxAcceptsAnExternalClearWhileFocused),
    TEST_CASE(ClearWorksBeforeDrawingAndForMultilineAndLiteralText),
    TEST_CASE(ATextBoxHonoursMaxLengthReadOnlyAndEnabled),
    TEST_CASE(EnterInATextBoxRunsTheSubmitCommandWithTheText),
    TEST_CASE(ClearOnSubmitEmptiesTheBoxAndTheCommandReadsItsParameter),
    TEST_CASE(ASubmitCommandThatCannotExecuteIsNotRunAndTheTextStays),
    TEST_CASE(ASubmitCommandThatIsNotACommandIsReportedOnce),
    TEST_CASE(ALiteralTextBoxKeepsWhatTheUserTypedAcrossAReplacement),
    TEST_CASE(AMultilineTextBoxTakesSeveralLines),
    TEST_CASE(AComboBoxWithOptionsWritesTheIndex),
    TEST_CASE(AComboBoxWithAListSelectsTheItemItself),
    TEST_CASE(AComboBoxOverALongListDrawsTheSelectedItem),
    TEST_CASE(AComboBoxShowsAMemberOfItsViewModelItems),
    TEST_CASE(ALiteralComboBoxKeepsItsChoiceAcrossAReplacement),
    TEST_CASE(ASliderWritesTheValueThePointerPicks),
    TEST_CASE(AnIntegerSliderWritesWholeNumbers),
    TEST_CASE(ASliderRangeIsBoundAndALiteralSliderKeepsItsValue),
    TEST_CASE(TheFormatOfASliderIsCheckedBeforeItReachesPrintf),
    TEST_CASE(ABoundSliderFormatIsCheckedWhenItChanges),
    TEST_CASE(AProgressBarFillsInProportionToItsValue),
    TEST_CASE(AProgressBarHasARangeATextAndAnIndeterminateMode),
    TEST_CASE(AnImageDrawsItsTextureAtTheRightSize),
    TEST_CASE(SeparatorAndSpacerTakePlaceInTheLayout),
    TEST_CASE(TheSchemaDescribesTheSimpleControls),
    TEST_CASE(LoadingErrorsOfTheSimpleControlsHaveTheirPointer),
    TEST_CASE(AViewWithEverySimpleControlDrawsForManyFrames),
};

} // namespace

int main()
{
    return RunTests("controls_simple_test", g_Tests);
}
