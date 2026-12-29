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

#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include <OverlayUi/UiHost.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

// ----- The application side ---------------------------------------------------------------------------------------------------------------

// Records what the host asks of the platform; can be told to throw.
struct Platform_t final : IHostPlatform_t
{
    void OnOverlayOpenChanged(bool open) override
    {
        if (ThrowOnOpen)
            throw std::runtime_error("the platform refused to capture the inputs");
        Opens.push_back(open);
    }

    std::string GetSettingsPath() const override
    {
        ++PathCalls;
        if (ThrowOnPath)
            throw std::runtime_error("the platform has no settings path");
        return Path;
    }

    std::chrono::steady_clock::time_point Now() const override { return Time; }

    std::vector<bool> Opens;
    mutable int PathCalls = 0;
    std::string Path;
    std::chrono::steady_clock::time_point Time = std::chrono::steady_clock::time_point(std::chrono::seconds(1000));
    bool ThrowOnOpen                           = false;
    bool ThrowOnPath                           = false;
};

struct Model_t : ViewModel_t
{
    Model_t() { Property("Summary", &Summary); }

    std::string Summary = "3 of 10";
};

// A host control: counts its frames per tag, and lets the test do something while it is being drawn (post a handler, remove a view...).
int g_LiveProbes = 0;
std::map<std::string, int> g_Draws;
std::function<void(const std::string &tag)> g_OnProbeDraw;

class Probe_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Probe_t> &type) { type.Property("Tag", &Probe_t::_Tag); }

    Probe_t() { ++g_LiveProbes; }
    ~Probe_t() override { --g_LiveProbes; }

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        ImGui::TextUnformatted("probe");
        ++g_Draws[_Tag];
        if (g_OnProbeDraw)
            g_OnProbeDraw(_Tag);
    }

  private:
    std::string _Tag;
};

// Refuses to be created.
class Refuser_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Refuser_t> &) {}

  protected:
    void OnInitialized() override { throw std::runtime_error("refused by the host"); }
    void OnDraw(const DrawContext_t &) override {}
};

// A queue, an ImGui context, a platform and a host, as an application has them. Holds a frame of the queue like the other fixtures (the host and the
// registries run in the queue); Frame.Release() lets a test drive the host from several threads.
struct HostFixture_t : QueueFixture_t
{
    explicit HostFixture_t(UiHostOptions_t options = {}, bool withPlatform = true)
    {
        g_LiveProbes  = 0;
        g_OnProbeDraw = nullptr;
        g_Draws.clear();

        if (withPlatform)
            options.Platform = &Platform;
        Host = std::make_unique<UiHost_t>(Queue, std::move(options));
        CHECK(Host->Controls().Register<Probe_t>("Probe"));
        CHECK(Host->Controls().Register<Refuser_t>("Refuser"));
    }

    ~HostFixture_t() { g_OnProbeDraw = nullptr; }

    // One ImGui frame that runs the frame of the host.
    FrameStats_t Run()
    {
        FrameStats_t stats;
        Context.RunFrame([&]() { stats = Host->Frame(); });
        return stats;
    }

    // Adds a view and checks that it was accepted.
    View_t *Add(std::string_view id, const std::string &json)
    {
        AddViewResult_t result = Host->AddView(id, json);
        if (!result.Ok())
            std::fprintf(stderr, "    AddView(%.*s): %s\n", static_cast<int>(id.size()), id.data(), result.ErrorText().c_str());
        CHECK(result.Ok());
        return result.View;
    }

    Platform_t Platform;
    ImGuiTestContext_t Context;
    std::unique_ptr<UiHost_t> Host; // Declared last: destroyed first, in the queue.
};

// A window with a Probe of the given tag. `showWhen` empty: the property is not given.
std::string ViewJson(std::string_view tag, std::string_view showWhen = "Always")
{
    std::string json = R"({"Type": "Window", "Name": "W", "Title": "T", "Content": {"Type": "Probe", "Tag": ")";
    json += tag;
    json += "\"}";
    if (!showWhen.empty())
    {
        json += R"(, "ShowWhen": ")";
        json += showWhen;
        json += "\"";
    }
    json += "}";
    return json;
}

float TextWidth(const std::string &text)
{
    return ImGui::CalcTextSize(text.c_str()).x;
}

bool Near(float a, float b)
{
    return std::fabs(a - b) < 0.5f;
}

// ----- Views: add, draw, remove -----------------------------------------------------------------------------------------------------------

void AViewIsAddedDrawnAndRemoved()
{
    HostFixture_t f;
    auto model = std::make_shared<Model_t>();
    CHECK(f.Host->ViewModels().Register("Main", model));

    // The root names its ViewModel in the registry of the host; it also owns the registries, so Window, StackPanel and Text are there.
    AddViewResult_t added = f.Host->AddView("Main", R"({"Type": "Window", "Name": "W", "Title": "T", "ShowWhen": "Always", "DataContext": "{Binding ViewModel=Main}",
        "Content": {"Type": "StackPanel", "Children": [{"Type": "Text", "Name": "Summary", "Text": "{Binding Summary}"}, {"Type": "Probe", "Tag": "p"}]}})");
    CHECK(added.Ok());
    if (!added.Ok())
    {
        std::fprintf(stderr, "    %s\n", added.ErrorText().c_str());
        return;
    }
    CHECK(added.ErrorText().empty());
    CHECK(f.Host->FindView("Main") == added.View);
    CHECK(f.Host->ViewIds() == std::vector<std::string>{"Main"});
    CHECK(f.Host->GetShowWhen("Main") == ShowWhen_e::Always);
    CHECK(!f.Host->GetShowWhen("Other").has_value());
    CHECK(f.Host->FindView("Other") == nullptr);
    CHECK(g_Draws["p"] == 0); // Added: not drawn until a frame.

    FrameStats_t stats = f.Run();
    CHECK(stats.Drawn && stats.ViewsDrawn == 1 && stats.TasksRun == 0 && !stats.OpenStateChanged);
    CHECK(g_Draws["p"] == 1);
    CHECK(added.View->Root().LastDrawnFrame() == ImGui::GetFrameCount());
    const Control_t *summary = added.View->FindByName("Summary");
    CHECK(summary != nullptr && Near(summary->LastRect().Width(), TextWidth("3 of 10")));

    model->Summary = "changed";
    f.Run();
    CHECK(Near(summary->LastRect().Width(), TextWidth("changed")));
    CHECK(f.Errors.empty());

    CHECK(f.Host->RemoveView("Main"));
    CHECK(f.Host->FindView("Main") == nullptr);
    CHECK(f.Host->ViewIds().empty());
    CHECK(!f.Host->RemoveView("Main"));
    CHECK(g_LiveProbes == 0); // The controls were destroyed with the view.

    stats = f.Run();
    CHECK(stats.Drawn && stats.ViewsDrawn == 0 && g_Draws["p"] == 2);

    // The same id can be used again.
    CHECK(f.Add("Main", ViewJson("again")) != nullptr);
    CHECK(f.Run().ViewsDrawn == 1 && g_Draws["again"] == 1);
}

void ViewsAreDrawnInTheOrderTheyWereAdded()
{
    HostFixture_t f;
    std::vector<std::string> order;
    g_OnProbeDraw = [&](const std::string &tag) { order.push_back(tag); };
    f.Add("A", ViewJson("a"));
    f.Add("B", ViewJson("b"));
    f.Add("C", ViewJson("c"));
    f.Run();
    CHECK((order == std::vector<std::string>{"a", "b", "c"}));
    CHECK((f.Host->ViewIds() == std::vector<std::string>{"A", "B", "C"}));
}

void AViewInErrorIsNotAddedAndTheErrorsAreReturned()
{
    HostFixture_t f;

    // A control of an unknown type: the error has its JSON pointer.
    AddViewResult_t result = f.Host->AddView("Bad", R"({"Type": "Window", "Content": {"Type": "StackPanel", "Children": [{"Type": "Text"}, {"Type": "Txt"}]}})");
    CHECK(!result.Ok() && result.Status == AddViewStatus_e::Invalid && result.View == nullptr);
    CHECK_SINGLE_ERROR(result.Errors, LoadErrorKind_e::UnknownType, "/Content/Children/1/Type");
    CHECK(!result.Errors.empty() && result.ErrorText() == "/Content/Children/1/Type: " + result.Errors[0].Message);
    CHECK(f.Host->FindView("Bad") == nullptr && f.Host->ViewIds().empty());

    // Not JSON.
    result = f.Host->AddView("Bad", R"({"Type": "Window",)");
    CHECK(!result.Ok() && result.Errors.size() == 1 && result.Errors[0].Kind == LoadErrorKind_e::Syntax);

    // ShowWhen: a value that is not one of the two, and a value of another kind.
    result = f.Host->AddView("Bad", R"({"Type": "Window", "Title": "T", "ShowWhen": "Sometimes"})");
    CHECK(!result.Ok());
    CHECK_SINGLE_ERROR(result.Errors, LoadErrorKind_e::InvalidValue, "/ShowWhen");
    result = f.Host->AddView("Bad", R"({"Type": "Window", "Title": "T", "ShowWhen": 3})");
    CHECK_SINGLE_ERROR(result.Errors, LoadErrorKind_e::InvalidValue, "/ShowWhen");

    // ShowWhen belongs to the root of the document, not to another control.
    result = f.Host->AddView("Bad", R"({"Type": "Window", "Title": "T", "Content": {"Type": "Text", "ShowWhen": "Always"}})");
    CHECK_SINGLE_ERROR(result.Errors, LoadErrorKind_e::UnknownProperty, "/Content/ShowWhen");

    // The code of the host refuses to create its control: all or nothing, nothing leaks.
    result = f.Host->AddView("Bad", R"({"Type": "Window", "Title": "T", "Content": {"Type": "StackPanel", "Children": [{"Type": "Probe"}, {"Type": "Refuser"}]}})");
    CHECK(!result.Ok() && !result.Errors.empty() && result.Errors[0].Kind == LoadErrorKind_e::Failed);
    CHECK(g_LiveProbes == 0);

    // An id that is empty, an id that is taken (the view in place is not touched).
    result = f.Host->AddView("", ViewJson("x"));
    CHECK(!result.Ok() && result.Status == AddViewStatus_e::InvalidId && !result.ErrorText().empty());
    View_t *first = f.Add("Taken", ViewJson("first"));
    result        = f.Host->AddView("Taken", ViewJson("second"));
    CHECK(!result.Ok() && result.Status == AddViewStatus_e::DuplicateId && result.Message.find("Taken") != std::string::npos);
    CHECK(f.Host->FindView("Taken") == first && g_LiveProbes == 1);
    f.Run();
    CHECK(g_Draws["first"] == 1 && g_Draws["second"] == 0);

    // None of the failures added anything.
    CHECK(f.Host->ViewIds() == std::vector<std::string>{"Taken"});
}

void ADocumentParsedElsewhereIsAddedLikeAText()
{
    HostFixture_t f;
    DocumentResult_t parsed = ParseJsonDocument(ViewJson("doc", "OverlayOpen"));
    CHECK(parsed.Ok);
    AddViewResult_t result = f.Host->AddView("Doc", parsed.Document);
    CHECK(result.Ok() && f.Host->GetShowWhen("Doc") == ShowWhen_e::OverlayOpen);

    // The limits of the host apply to the text it reads.
    UiHostOptions_t options;
    options.Limits.MaxDocumentBytes = 40;
    HostFixture_t small(options);
    result = small.Host->AddView("Big", ViewJson("big"));
    CHECK(!result.Ok());
    CHECK_SINGLE_ERROR(result.Errors, LoadErrorKind_e::Limit, "");
}

void TheRegistriesBelongToTheHost()
{
    HostFixture_t f;
    auto model = std::make_shared<Model_t>();
    CHECK(f.Host->ViewModels().Register("Main", model));
    CHECK(f.Host->Converters().Register("Shout", [](const Value_t &value, const Value_t &) -> std::optional<Value_t> { return Value_t(value.AsString() + "!"); }));
    CHECK(f.Host->Converters().Find("Not") != nullptr); // The built-ins are there.
    CHECK(f.Host->Controls().Find("Window") != nullptr && f.Host->Controls().Find("Probe") != nullptr);

    View_t *view = f.Add("V", R"({"Type": "Window", "Title": "T", "ShowWhen": "Always", "DataContext": "{Binding ViewModel=Main}",
        "Content": {"Type": "Text", "Name": "Shouted", "Text": "{Binding Summary, Converter=Shout}"}})");
    if (view == nullptr)
        return;
    f.Run();
    CHECK(Near(view->FindByName("Shouted")->LastRect().Width(), TextWidth("3 of 10!")));

    // The Custom draw functions belong to the host too, and its loader resolves them.
    int customDraws = 0;
    CHECK(f.Host->CustomRenderers().Register("Graph", [&customDraws](const CustomDrawContext_t &) { ++customDraws; }));
    View_t *custom = f.Add("C", R"({"Type": "Window", "Title": "C", "ShowWhen": "Always", "Content": {"Type": "Custom", "Renderer": "Graph"}})");
    CHECK(custom != nullptr);
    f.Run();
    CHECK(customDraws == 1);
    CHECK(!f.Host->AddView("D", R"({"Type": "Window", "Title": "D", "Content": {"Type": "Custom", "Renderer": "Missing"}})").Ok());

    // The registries of two hosts are not shared.
    HostFixture_t other;
    CHECK(other.Host->Converters().Find("Shout") == nullptr);
    CHECK(other.Host->CustomRenderers().Find("Graph") == nullptr);
    CHECK(other.Host->ViewModels().Find("Main") == nullptr);

    // A host that wants none of the built-ins.
    UiHostOptions_t options;
    options.RegisterBuiltInControls   = false;
    options.RegisterBuiltInConverters = false;
    HostFixture_t bare(options);
    CHECK(bare.Host->Controls().Find("Window") == nullptr && bare.Host->Controls().Find("Probe") != nullptr);
    CHECK(bare.Host->Converters().Find("Not") == nullptr);
    CHECK(!bare.Host->AddView("V", ViewJson("x")).Ok());
}

// ----- Open --------------------------------------------------------------------------------------------------------------------------------

void AnOverlayOpenViewIsNotDrawnWhileTheOverlayIsClosed()
{
    HostFixture_t f;
    f.Add("Always", ViewJson("always", "Always"));
    f.Add("Open", ViewJson("open", "OverlayOpen"));
    f.Add("Default", ViewJson("default", "")); // No ShowWhen: OverlayOpen.
    CHECK(f.Host->GetShowWhen("Always") == ShowWhen_e::Always);
    CHECK(f.Host->GetShowWhen("Open") == ShowWhen_e::OverlayOpen);
    CHECK(f.Host->GetShowWhen("Default") == ShowWhen_e::OverlayOpen);

    FrameStats_t stats = f.Run();
    CHECK(stats.ViewsDrawn == 1 && g_Draws["always"] == 1 && g_Draws["open"] == 0 && g_Draws["default"] == 0);

    // A request is not applied by the call: the frame applies it.
    f.Host->RequestOpen(true);
    CHECK(f.Host->IsOpenRequested() && !f.Host->IsOpen());
    CHECK(f.Platform.Opens.empty());
    stats = f.Run();
    CHECK(f.Host->IsOpen() && stats.OpenStateChanged && stats.ViewsDrawn == 3);
    CHECK(g_Draws["always"] == 2 && g_Draws["open"] == 1 && g_Draws["default"] == 1);

    f.Host->RequestOpen(false);
    stats = f.Run();
    CHECK(!f.Host->IsOpen() && stats.OpenStateChanged && stats.ViewsDrawn == 1);
    CHECK(g_Draws["always"] == 3 && g_Draws["open"] == 1);
}

void ThePlatformIsCalledOncePerEffectiveChange()
{
    HostFixture_t f;
    f.Add("V", ViewJson("v", "OverlayOpen"));

    f.Run();
    CHECK(f.Platform.Opens.empty()); // Closed at the start: nothing to say.

    f.Host->RequestOpen(true);
    f.Host->RequestOpen(true);
    f.Run();
    f.Run();
    CHECK((f.Platform.Opens == std::vector<bool>{true}));

    f.Host->RequestOpen(true); // Already open.
    f.Run();
    CHECK(f.Platform.Opens.size() == 1);

    // Two toggles between two frames cancel out.
    f.Host->RequestToggle();
    f.Host->RequestToggle();
    CHECK(f.Host->IsOpenRequested());
    FrameStats_t stats = f.Run();
    CHECK(!stats.OpenStateChanged && f.Platform.Opens.size() == 1 && f.Host->IsOpen());

    // A request to close then to open again, between two frames: nothing changed either.
    f.Host->RequestOpen(false);
    f.Host->RequestOpen(true);
    f.Run();
    CHECK(f.Platform.Opens.size() == 1);

    f.Host->RequestToggle();
    stats = f.Run();
    CHECK(stats.OpenStateChanged && !f.Host->IsOpen());
    CHECK((f.Platform.Opens == std::vector<bool>{true, false}));

    f.Host->RequestOpen(false);
    f.Run();
    CHECK(f.Platform.Opens.size() == 2);
}

void AHandlerThatAsksToOpenIsAppliedByTheSameFrame()
{
    HostFixture_t f;
    f.Add("V", ViewJson("v", "OverlayOpen"));

    bool openedWhenDrawn = false;
    g_OnProbeDraw        = [&](const std::string &) { openedWhenDrawn = f.Platform.Opens.size() == 1 && f.Host->IsOpen(); };

    // The handler only records the request; the frame runs the handlers first, applies the state, calls the platform, then draws.
    f.Queue.Post([&]() { f.Host->RequestOpen(true); });
    CHECK(f.Platform.Opens.empty() && !f.Host->IsOpen());
    const FrameStats_t stats = f.Run();
    CHECK(stats.TasksRun == 1 && stats.OpenStateChanged && stats.ViewsDrawn == 1);
    CHECK(openedWhenDrawn);
    CHECK((f.Platform.Opens == std::vector<bool>{true}));

    f.Queue.Post([&]() { f.Host->RequestToggle(); });
    f.Run();
    CHECK(!f.Host->IsOpen() && f.Platform.Opens.size() == 2);
}

void CloseGivesTheInputsBackWithoutAFrame()
{
    HostFixture_t f;
    f.Add("V", ViewJson("v", "OverlayOpen"));

    f.Host->Close(true); // Closed already: nothing to say.
    CHECK(f.Platform.Opens.empty());

    f.Host->RequestOpen(true);
    f.Run();
    CHECK(f.Host->IsOpen());
    f.Host->Close(true);
    CHECK(!f.Host->IsOpen() && !f.Host->IsOpenRequested());
    CHECK((f.Platform.Opens == std::vector<bool>{true, false}));
    CHECK(f.Run().ViewsDrawn == 0);
    CHECK(f.Platform.Opens.size() == 2); // The frame has nothing to apply.

    // Without notification: the platform is not called.
    f.Host->RequestOpen(true);
    f.Run();
    f.Host->Close(false);
    CHECK(!f.Host->IsOpen() && f.Platform.Opens.size() == 3);
    f.Run();
    CHECK(f.Platform.Opens.size() == 3);
}

void ARequestFromAnotherThreadIsAppliedByTheFrame()
{
    HostFixture_t f;
    f.Add("V", ViewJson("v", "OverlayOpen"));
    f.Frame.Release(); // The frame takes the execution lock itself; the requesting thread takes none.

    std::atomic<bool> done{false};
    std::thread requester(
        [&]()
        {
            for (int i = 0; i < 3000; ++i)
            {
                f.Host->RequestToggle();
                if (i % 7 == 0)
                    f.Host->RequestOpen(i % 2 == 0);
            }
            done.store(true);
        });

    while (!done.load())
        f.Run();
    requester.join();

    f.Host->RequestOpen(true);
    f.Run();
    CHECK(f.Host->IsOpen());

    // Every call of the platform was a change: the two states alternate, starting with an opening, and the last one is the final state.
    const std::vector<bool> &opens = f.Platform.Opens;
    CHECK(!opens.empty() && opens.front() == true && opens.back() == true);
    for (size_t i = 1; i < opens.size(); ++i)
        CHECK(opens[i] != opens[i - 1]);

    f.Frame = f.Queue.EnterFrame(); // The fixture destroys the host in the queue.
}

void TheNullPlatformIsTheDefault()
{
    HostFixture_t f({}, false);
    f.Add("V", ViewJson("v", "OverlayOpen"));
    CHECK(&f.Host->Platform() != &f.Platform);

    f.Host->RequestOpen(true);
    CHECK(f.Run().ViewsDrawn == 1 && f.Host->IsOpen());
    f.Host->RequestOpen(false);
    f.Run();
    CHECK(!f.Host->IsOpen());
    CHECK(!f.Host->SaveSettings()); // No path.

    const auto before = std::chrono::steady_clock::now();
    const auto now    = f.Host->Now();
    CHECK(now >= before && now <= std::chrono::steady_clock::now());
}

void TheClockIsThePlatformsOne()
{
    HostFixture_t f;
    CHECK(f.Host->Now() == f.Platform.Time);
    f.Platform.Time += std::chrono::milliseconds(250);
    CHECK(f.Host->Now() == f.Platform.Time);
}

void AThrowingPlatformIsReportedAndTheFrameGoesOn()
{
    HostFixture_t f;
    f.Add("V", ViewJson("v", "OverlayOpen"));
    f.Platform.ThrowOnPath = true;
    f.Platform.ThrowOnOpen = true;

    f.Host->RequestOpen(true);
    const FrameStats_t stats = f.Run();
    CHECK(stats.Drawn && stats.OpenStateChanged && stats.ViewsDrawn == 1 && f.Host->IsOpen()); // The change stands.
    CHECK(f.Count("the platform has no settings path") == 1);
    CHECK(f.Count("the platform refused to capture the inputs") == 1);

    f.Run();
    CHECK(f.Errors.size() == 2);
}

// ----- Settings ----------------------------------------------------------------------------------------------------------------------------

std::string ReadFile(const std::filesystem::path &path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream content;
    content << file.rdbuf();
    return content.str();
}

void TheSettingsAreLoadedOncePerContextAndSavedWhenTheOverlayCloses()
{
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("overlay_ui_host_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ini");
    {
        std::ofstream file(path, std::ios::binary);
        file << "[Window][T###V/W]\nPos=321,123\nSize=260,190\n";
    }

    {
        HostFixture_t f;
        f.Platform.Path = path.generic_u8string();
        View_t *view    = f.Add("V", R"({"Type": "Window", "Name": "W", "Title": "T", "Position": [10, 10], "Size": [200, 100], "ShowWhen": "Always"})");
        if (view == nullptr)
            return;

        // The first frame loads the file before the window exists: the window is where the file puts it, not where the view says (FirstUseEver).
        f.Run();
        CHECK(view->Root().LastRect().Min.x == 321.0f && view->Root().LastRect().Min.y == 123.0f);
        CHECK(view->Root().LastRect().Width() == 260.0f && view->Root().LastRect().Height() == 190.0f);
        CHECK(f.Platform.PathCalls == 1);
        CHECK(ImGui::GetIO().IniFilename == nullptr);

        // Once per context.
        f.Run();
        f.Run();
        CHECK(f.Platform.PathCalls == 1);

        // The adapter says the context changed: loaded again by the next frame.
        f.Host->OnImGuiContextChanged();
        f.Run();
        CHECK(f.Platform.PathCalls == 2);
        f.Run();
        CHECK(f.Platform.PathCalls == 2);

        // A new context (another address, or the same address with a lower frame count) is noticed by itself.
        {
            ImGuiTestContext_t other;
            other.RunFrame([&]() { f.Host->Frame(); });
            CHECK(f.Platform.PathCalls == 3);
        }

        // Opening saves nothing; closing saves.
        std::filesystem::remove(path);
        f.Host->RequestOpen(true);
        f.Run();
        CHECK(!std::filesystem::exists(path));
        f.Host->RequestOpen(false);
        f.Run();
        CHECK(std::filesystem::exists(path));
        // ImGui writes the part of the name after "###".
        const std::string saved = ReadFile(path);
        CHECK(saved.find("[Window][V/W]") != std::string::npos && saved.find("Pos=321,123") != std::string::npos);
        CHECK((f.Platform.Opens == std::vector<bool>{true, false}));
    }

    std::filesystem::remove(path);
}

void WithoutASettingsPathImGuisOwnSettingsAreLeftAlone()
{
    HostFixture_t f({}, false);
    f.Add("V", ViewJson("v"));

    static const char *const kSentinel = "overlay_ui_host_test_sentinel.ini";
    f.Context.NewFrame();
    ImGui::GetIO().IniFilename = kSentinel;
    f.Host->Frame();
    CHECK(ImGui::GetIO().IniFilename == kSentinel);
    ImGui::GetIO().IniFilename = nullptr; // So that ImGui never writes a file for it.
    f.Context.Render();

    CHECK(!f.Host->SaveSettings());
}

// ----- Handlers and the frame --------------------------------------------------------------------------------------------------------------

void HandlersRunBeforeTheDrawAndAHandlerPostedWhileDrawingWaitsForTheNextFrame()
{
    HostFixture_t f;
    auto model = std::make_shared<Model_t>();
    CHECK(f.Host->ViewModels().Register("Main", model));
    View_t *view = f.Add("V", R"({"Type": "Window", "Title": "T", "ShowWhen": "Always", "DataContext": "{Binding ViewModel=Main}",
        "Content": {"Type": "StackPanel", "Children": [{"Type": "Text", "Name": "Summary", "Text": "{Binding Summary}"}, {"Type": "Probe", "Tag": "poster"}]}})");
    if (view == nullptr)
        return;

    // A handler posted before the frame runs first: what it changed is drawn by the same frame.
    f.Queue.Post([&]() { model->Summary = "from a handler"; });
    FrameStats_t stats = f.Run();
    CHECK(stats.TasksRun == 1);
    CHECK(Near(view->FindByName("Summary")->LastRect().Width(), TextWidth("from a handler")));

    // A handler posted by the drawing itself does not run in that frame.
    int ran       = 0;
    bool posted   = false;
    g_OnProbeDraw = [&](const std::string &tag)
    {
        if (tag == "poster" && !posted)
        {
            posted = true;
            CHECK(f.Queue.Post([&]() { ++ran; }));
        }
    };
    stats = f.Run();
    CHECK(posted && ran == 0 && stats.TasksRun == 0);
    stats = f.Run();
    CHECK(ran == 1 && stats.TasksRun == 1);
    stats = f.Run();
    CHECK(ran == 1 && stats.TasksRun == 0);
}

void ViewsAddedAndRemovedWhileDrawingTakeEffectAfterTheLoop()
{
    HostFixture_t f;
    f.Add("A", ViewJson("a"));
    f.Add("B", ViewJson("b"));

    // The first view, while it is drawn: removes the second one (before its turn), adds a third, looks at what the host says.
    bool sawBGone = false, sawCThere = false, step = true;
    g_OnProbeDraw = [&](const std::string &tag)
    {
        if (tag != "a" || !step)
            return;
        step = false;
        CHECK(f.Host->RemoveView("B"));
        CHECK(f.Host->AddView("C", ViewJson("c")).Ok());
        sawBGone  = f.Host->FindView("B") == nullptr;
        sawCThere = f.Host->FindView("C") != nullptr;
        CHECK(f.Host->AddView("B", ViewJson("b2")).Ok()); // The removed id is free at once.
    };

    FrameStats_t stats = f.Run();
    CHECK(sawBGone && sawCThere);
    CHECK(g_Draws["a"] == 1 && g_Draws["b"] == 0 && g_Draws["c"] == 0 && g_Draws["b2"] == 0); // The old B was skipped, the new ones wait.
    CHECK(stats.ViewsDrawn == 1);
    CHECK((f.Host->ViewIds() == std::vector<std::string>{"A", "C", "B"}));
    CHECK(g_LiveProbes == 3); // The first B was destroyed when the loop ended.

    stats = f.Run();
    CHECK(stats.ViewsDrawn == 3 && g_Draws["c"] == 1 && g_Draws["b2"] == 1);

    // A view removes itself in its own drawing.
    g_OnProbeDraw = [&](const std::string &tag)
    {
        if (tag == "c")
            CHECK(f.Host->RemoveView("C"));
    };
    stats = f.Run();
    CHECK(stats.ViewsDrawn == 3 && g_Draws["b2"] == 2);
    CHECK((f.Host->ViewIds() == std::vector<std::string>{"A", "B"}));
    CHECK(g_LiveProbes == 2);
    CHECK(f.Run().ViewsDrawn == 2);
    CHECK(f.Errors.empty());
}

void ANestedFrameIsRefused()
{
    HostFixture_t f;
    f.Add("V", ViewJson("v"));

    FrameStats_t nested;
    nested.Drawn             = true;
    g_OnProbeDraw            = [&](const std::string &) { nested = f.Host->Frame(); };
    const FrameStats_t stats = f.Run();
    CHECK(stats.Drawn && stats.ViewsDrawn == 1);
    CHECK(!nested.Drawn && nested.ViewsDrawn == 0);
    CHECK(f.Count("inside a frame") == 1);
}

void AnExceptionWhileDrawingDoesNotStopTheOtherViews()
{
    HostFixture_t f;
    f.Add("Bad", ViewJson("bad"));
    f.Add("Good", ViewJson("good"));
    g_OnProbeDraw = [](const std::string &tag)
    {
        if (tag == "bad")
            throw std::runtime_error("the host's drawing failed");
    };

    for (int frame = 0; frame < 3; ++frame)
        CHECK(f.Run().ViewsDrawn == 2); // ImGui would assert at the end of the frame on an unbalanced stack.
    CHECK(g_Draws["good"] == 3);
    CHECK(f.Count("the host's drawing failed") == 1); // Reported once while it keeps failing.
}

void AFrameWithoutAnImGuiContextRunsTheHandlersOnly()
{
    HostFixture_t f;
    f.Add("V", ViewJson("v"));

    ImGuiContext *context = f.Context.GetContext();
    int ran               = 0;
    f.Queue.Post([&]() { ++ran; });

    ImGui::SetCurrentContext(nullptr);
    const FrameStats_t stats = f.Host->Frame();
    ImGui::SetCurrentContext(context);

    CHECK(!stats.Drawn && stats.TasksRun == 1 && ran == 1);
    CHECK(f.Count("no current ImGui context") == 1);
    CHECK(f.Run().ViewsDrawn == 1);
}

// ----- Life --------------------------------------------------------------------------------------------------------------------------------

void TheHostIsDestroyedAndRecreatedOnAFreshQueue()
{
    g_LiveProbes = 0;
    g_Draws.clear();
    g_OnProbeDraw = nullptr;

    ImGuiTestContext_t context; // The renderer stays; the queue and the host do not.

    for (int cycle = 0; cycle < 3; ++cycle)
    {
        QueueFixture_t queue;
        Platform_t platform;
        auto model  = std::make_shared<Model_t>();
        int dropped = 0;
        int ran     = 0;

        {
            UiHostOptions_t options;
            options.Platform = &platform;
            UiHost_t host(queue.Queue, options);
            CHECK(host.Controls().Register<Probe_t>("Probe"));
            CHECK(host.ViewModels().Register("Main", model));
            CHECK(host.AddView("Always", ViewJson("always", "Always")).Ok());
            CHECK(host.AddView("Open", ViewJson("open", "OverlayOpen")).Ok());

            FrameStats_t stats;
            context.RunFrame([&]() { stats = host.Frame(); });
            CHECK(stats.ViewsDrawn == 1);

            host.RequestOpen(true);
            context.RunFrame([&]() { stats = host.Frame(); });
            CHECK(stats.ViewsDrawn == 2 && host.IsOpen());
            CHECK(g_LiveProbes == 2);

            // A handler that was never run is destroyed (not run) with the queue; the host is destroyed after, in the stopped queue.
            struct Dropper_t
            {
                Dropper_t(int *dropped, int *ran)
                    : Dropped(dropped)
                    , Ran(ran)
                {
                }
                Dropper_t(Dropper_t &&other) noexcept
                    : Dropped(other.Dropped)
                    , Ran(other.Ran)
                {
                    other.Dropped = nullptr;
                }
                ~Dropper_t()
                {
                    if (Dropped != nullptr)
                        ++*Dropped;
                }
                void operator()() const { ++*Ran; }
                int *Dropped;
                int *Ran;
            };
            CHECK(queue.Queue.Post(Dropper_t(&dropped, &ran)));
            queue.Queue.Stop();

            context.NewFrame();
            stats = host.Frame(); // Stopped: nothing is drawn, nothing runs.
            context.Render();
            CHECK(!stats.Drawn && stats.ViewsDrawn == 0 && stats.TasksRun == 0);
        }

        CHECK(dropped == 1 && ran == 0);
        CHECK(g_LiveProbes == 0);                           // The views and their controls went with the host.
        CHECK((platform.Opens == std::vector<bool>{true})); // The destructor does not call the platform.
        CHECK(queue.Errors.empty());
    }
}

const TestCase_t g_Tests[] = {
    TEST_CASE(AViewIsAddedDrawnAndRemoved),
    TEST_CASE(ViewsAreDrawnInTheOrderTheyWereAdded),
    TEST_CASE(AViewInErrorIsNotAddedAndTheErrorsAreReturned),
    TEST_CASE(ADocumentParsedElsewhereIsAddedLikeAText),
    TEST_CASE(TheRegistriesBelongToTheHost),
    TEST_CASE(AnOverlayOpenViewIsNotDrawnWhileTheOverlayIsClosed),
    TEST_CASE(ThePlatformIsCalledOncePerEffectiveChange),
    TEST_CASE(AHandlerThatAsksToOpenIsAppliedByTheSameFrame),
    TEST_CASE(CloseGivesTheInputsBackWithoutAFrame),
    TEST_CASE(ARequestFromAnotherThreadIsAppliedByTheFrame),
    TEST_CASE(TheNullPlatformIsTheDefault),
    TEST_CASE(TheClockIsThePlatformsOne),
    TEST_CASE(AThrowingPlatformIsReportedAndTheFrameGoesOn),
    TEST_CASE(TheSettingsAreLoadedOncePerContextAndSavedWhenTheOverlayCloses),
    TEST_CASE(WithoutASettingsPathImGuisOwnSettingsAreLeftAlone),
    TEST_CASE(HandlersRunBeforeTheDrawAndAHandlerPostedWhileDrawingWaitsForTheNextFrame),
    TEST_CASE(ViewsAddedAndRemovedWhileDrawingTakeEffectAfterTheLoop),
    TEST_CASE(ANestedFrameIsRefused),
    TEST_CASE(AnExceptionWhileDrawingDoesNotStopTheOtherViews),
    TEST_CASE(AFrameWithoutAnImGuiContextRunsTheHandlersOnly),
    TEST_CASE(TheHostIsDestroyedAndRecreatedOnAFreshQueue),
};

} // namespace

int main()
{
    return RunTests("host_test", g_Tests);
}
