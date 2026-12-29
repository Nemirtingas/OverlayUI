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

// Runtime loading, the way an application uses it: a view compiled into the binary (overlay_ui_embed_views), replaced while the application runs by
// a file of a watched folder (DiskViewSource_t) and by a document given by code (ViewStore_t, the Runtime layer), every layer drawn bound to the same
// ViewModel. A refused document changes nothing that is displayed and is reported (the result, the diagnostics); removing a layer brings back the one
// under it.

#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include <OverlayUi/DiskViewSource.h>
#include <OverlayUi/EmbeddedViews.h>
#include <OverlayUi/Tools.h>
#include <OverlayUi/UiHost.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <thread>

OVERLAYUI_DECLARE_EMBEDDED_VIEWS(Reload)

using namespace OverlayUi;
using namespace OverlayUi::Tests;
using namespace std::chrono_literals;

namespace
{

class CounterViewModel_t : public ViewModel_t
{
  public:
    CounterViewModel_t()
    {
        Property("Count", &Count);
        Property("Note", &Note);
        Property("Secret", &Secret);
        Property("Enabled", &Enabled);
        Command("Increment", [this](const Value_t &) { ++Count; });
    }

    int64_t Count = 0;
    std::string Note;
    std::string Secret;
    bool Enabled = false;
};

// The value a control would draw for `property`, read from the snapshot of the view (what DumpViewTree reports to the tools).
std::string Drawn(UiHost_t &host, const std::string &viewId, const std::string &controlName, const std::string &property)
{
    std::function<std::string(const ControlSnapshot_t &)> find = [&](const ControlSnapshot_t &node) -> std::string
    {
        if (node.Name == controlName)
        {
            for (const PropertySnapshot_t &p : node.Properties)
            {
                if (p.Name == property)
                    return p.Value.AsString("<not a string>");
            }
            return "<no property>";
        }
        for (const ControlSnapshot_t &child : node.Children)
        {
            std::string found = find(child);
            if (found != "<missing>")
                return found;
        }
        return "<missing>";
    };

    const std::optional<ControlSnapshot_t> tree = host.DumpViewTree(viewId);
    return tree ? find(*tree) : "<no view>";
}

std::optional<ViewLayer_e> ActiveLayer(UiHost_t &host, const std::string &viewId)
{
    for (const ViewDescription_t &view : host.DescribeViews())
    {
        if (view.Id == viewId)
            return view.ActiveLayer;
    }
    return std::nullopt;
}

struct ReloadFixture_t : QueueFixture_t
{
    explicit ReloadFixture_t(UiHostOptions_t options = {})
    {
        Host = std::make_unique<UiHost_t>(Queue, std::move(options));
        CHECK(Host->ViewModels().Register("Counter", Model));
    }

    // Loads the embedded table, the way an application does at start-up: every view is the Embedded layer of its id.
    void LoadEmbedded()
    {
        for (const EmbeddedView_t &view : GetEmbeddedViews_Reload().Views())
        {
            const AddViewResult_t result = Host->AddView(view.Name, std::string(view.Content));
            if (!result.Ok())
                std::fprintf(stderr, "    AddView(%.*s): %s\n", static_cast<int>(view.Name.size()), view.Name.data(), result.ErrorText().c_str());
            CHECK(result.Ok());
        }
    }

    void Draw()
    {
        Context.RunFrame([&] { Host->Frame(); });
    }

    std::shared_ptr<CounterViewModel_t> Model = std::make_shared<CounterViewModel_t>();
    ImGuiTestContext_t Context;
    std::unique_ptr<UiHost_t> Host; // Last: destroyed first, in the queue.
};

// SetView, reporting the errors of a refusal.
bool Set(UiHost_t &host, const std::string &id, ViewLayer_e layer, const std::string &json)
{
    const SetViewResult_t result = host.ViewStore().SetView(id, layer, json);
    if (!result.Ok)
    {
        std::fprintf(stderr, "    SetView(%s) refused: %s\n", id.c_str(), result.Message.c_str());
        PrintErrors(result.Errors);
    }
    return result.Ok;
}

const char *kRuntimeCounter = R"({"Type":"Window","Name":"Counter","Title":"Counter","ShowWhen":"Always","DataContext":"{Binding ViewModel=Counter}",
  "Content":{"Type":"StackPanel","Children":[
    {"Type":"Text","Name":"Label","Text":"Runtime"},
    {"Type":"Text","Name":"Value","Text":"{Binding Count, Converter=Format, ConverterParameter='Count: {0}'}"},
    {"Type":"TextBox","Name":"Edit","Text":"{Binding Note, Mode=TwoWay}"}]}})";

const char *kDiskCounter = R"({"Type":"Window","Name":"Counter","Title":"Counter","ShowWhen":"Always","DataContext":"{Binding ViewModel=Counter}",
  "Content":{"Type":"StackPanel","Children":[
    {"Type":"Text","Name":"Label","Text":"Disk"},
    {"Type":"Text","Name":"Value","Text":"{Binding Count, Converter=ToString}"}]}})";

// ----- Tests ----------------------------------------------------------------------------------------------------------------------------------

void EmbeddedViewIsDrawnBoundToItsViewModel()
{
    ReloadFixture_t f;
    f.LoadEmbedded();
    CHECK(f.Host->ViewIds().size() == 1);
    CHECK(ActiveLayer(*f.Host, "Counter") == ViewLayer_e::Embedded);

    f.Draw();
    CHECK(Drawn(*f.Host, "Counter", "Label", "Text") == "Embedded");
    CHECK(Drawn(*f.Host, "Counter", "Value", "Text") == "0");

    CHECK(f.Model->Invoke("Increment") == Status_e::Ok);
    f.Draw();
    CHECK(Drawn(*f.Host, "Counter", "Value", "Text") == "1");
    CHECK(f.Errors.empty());
}

void RuntimeDocumentReplacesTheViewAndKeepsTheModel()
{
    ReloadFixture_t f;
    f.LoadEmbedded();
    f.Model->Count = 41;
    f.Draw();

    ViewStore_t &store = f.Host->ViewStore();
    CHECK(Set(*f.Host, "Counter", ViewLayer_e::Runtime, kRuntimeCounter));
    CHECK(ActiveLayer(*f.Host, "Counter") == ViewLayer_e::Runtime);
    CHECK(store.GetViewSource("Counter")->Text == kRuntimeCounter);

    f.Draw();
    CHECK(Drawn(*f.Host, "Counter", "Label", "Text") == "Runtime");
    CHECK(Drawn(*f.Host, "Counter", "Value", "Text") == "Count: 41");

    // The model is the application's: the new controls follow it, and a TwoWay binding writes into it.
    CHECK(f.Model->Invoke("Increment") == Status_e::Ok);
    f.Draw();
    CHECK(Drawn(*f.Host, "Counter", "Value", "Text") == "Count: 42");

    // Replacing the runtime document again bumps its revision.
    const uint64_t revision = store.GetViewSource("Counter")->Revision;
    CHECK(Set(*f.Host, "Counter", ViewLayer_e::Runtime, kRuntimeCounter));
    CHECK(store.GetViewSource("Counter")->Revision > revision);
    CHECK(f.Errors.empty());
}

void RefusedDocumentChangesNothingAndIsReported()
{
    ReloadFixture_t f;
    f.LoadEmbedded();
    ViewStore_t &store = f.Host->ViewStore();
    CHECK(Set(*f.Host, "Counter", ViewLayer_e::Runtime, kRuntimeCounter));
    f.Draw();
    View_t *displayed = f.Host->FindView("Counter");

    // A syntax error, then a document that parses but does not load (an unknown control, a bad binding): both refused with their JSON pointer.
    const SetViewResult_t syntax = store.SetView("Counter", ViewLayer_e::Runtime, R"({"Type":"Window",)");
    CHECK(!syntax.Ok && !syntax.Errors.empty());
    const SetViewResult_t invalid = store.SetView(
        "Counter",
        ViewLayer_e::Runtime,
        R"({"Type":"Window","ShowWhen":"Always","Content":{"Type":"StackPanel","Children":[{"Type":"Text","Text":"ok"},{"Type":"NoSuchControl"}]}})");
    CHECK(!invalid.Ok);
    CHECK(HasError(invalid.Errors, LoadErrorKind_e::UnknownType, "/Content/Children/1/Type"));
    if (!HasError(invalid.Errors, LoadErrorKind_e::UnknownType, "/Content/Children/1/Type"))
        PrintErrors(invalid.Errors);

    // The displayed view is the same object, from the same source, and still drawn.
    CHECK(f.Host->FindView("Counter") == displayed);
    CHECK(store.GetViewSource("Counter")->Text == kRuntimeCounter);
    f.Draw();
    CHECK(Drawn(*f.Host, "Counter", "Label", "Text") == "Runtime");

    // The diagnostics journal keeps what was refused, by view.
    bool journaled = false;
    for (const DiagnosticEntry_t &entry : f.Host->Diagnostics().LastErrors())
        journaled = journaled || (entry.ViewId == "Counter" && entry.Kind == DiagnosticKind_e::Load);
    CHECK(journaled);
}

// A Disk or Runtime document has the rights of an Embedded one: it binds, writes and invokes any member of a registered model, with no warning.
void InjectedDocumentsBindAnyMember()
{
    ReloadFixture_t f;
    f.LoadEmbedded();
    f.Model->Secret    = "hidden";
    const char *design = R"({"Type":"Window","Name":"Counter","ShowWhen":"Always","DataContext":"{Binding ViewModel=Counter}",
      "Content":{"Type":"StackPanel","Children":[
        {"Type":"TextBox","Name":"EditSecret","Text":"{Binding Secret, Mode=TwoWay}"},
        {"Type":"Text","Name":"ShowSecret","Text":"{Binding Secret}"},
        {"Type":"Button","Name":"Plus","Text":"+","Command":"{Binding Increment}"}]}})";

    for (ViewLayer_e layer : {ViewLayer_e::Disk, ViewLayer_e::Runtime})
    {
        const SetViewResult_t loaded = f.Host->ViewStore().SetView("Counter", layer, design);
        CHECK(loaded.Ok && loaded.Errors.empty());
        if (!loaded.Ok)
            PrintErrors(loaded.Errors);
        CHECK(ActiveLayer(*f.Host, "Counter") == layer);
        f.Draw();
        CHECK(Drawn(*f.Host, "Counter", "ShowSecret", "Text") == "hidden");
    }

    // No load or binding error is journaled for the view.
    for (const DiagnosticEntry_t &entry : f.Host->Diagnostics().Entries())
        CHECK(entry.ViewId != "Counter");
    CHECK(f.Errors.empty());
}

// Default options, no per-member setting: a Runtime view replaces the embedded one with TwoWay bindings and command buttons and loads with no
// error; a write through it and a command run take effect; the tools list and read the same members.
void RuntimeViewWritesAndInvokesWithDefaultOptions()
{
    ReloadFixture_t f;
    f.LoadEmbedded();
    f.Draw();

    const char *design           = R"({"Type":"Window","Name":"Counter","Title":"","ShowWhen":"Always","Closable":false,
      "Flags":["NoSavedSettings","NoMove","NoCollapse","AlwaysAutoResize"],"DataContext":"{Binding ViewModel=Counter}",
      "Content":{"Type":"StackPanel","Children":[
        {"Type":"CheckBox","Name":"Toggle","Text":"Enabled","IsChecked":"{Binding Enabled, Mode=TwoWay}"},
        {"Type":"Button","Name":"Plus","Text":"+","Command":"{Binding Increment}"}]}})";
    const SetViewResult_t loaded = f.Host->ViewStore().SetView("Counter", ViewLayer_e::Runtime, design);
    CHECK(loaded.Ok && loaded.Errors.empty());
    if (!loaded.Ok)
        PrintErrors(loaded.Errors);
    CHECK(ActiveLayer(*f.Host, "Counter") == ViewLayer_e::Runtime);
    f.Draw();
    f.Draw();

    auto click = [&](const char *name)
    {
        const Control_t *control = f.Host->FindView("Counter")->FindByName(name);
        CHECK(control != nullptr);
        if (control == nullptr)
            return;
        ImGui::GetIO().AddMousePosEvent(control->LastRect().Center().x, control->LastRect().Center().y);
        f.Draw();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        f.Draw();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        f.Draw();
        f.Draw(); // The handlers posted by the click run at the start of the next frame.
    };

    CHECK(!f.Model->Enabled && f.Model->Count == 0);
    click("Toggle");
    CHECK(f.Model->Enabled);
    click("Plus");
    CHECK(f.Model->Count == 1);

    // The tools see every member, with no scope, and read their values.
    ToolRegistry_t registry;
    CHECK(RegisterUiTools(*f.Host, registry));
    const ToolResult_t listed = registry.Call("ui_list_viewmodels", "{}");
    CHECK(listed.Ok);
    for (const char *member : {"Count", "Note", "Secret", "Enabled", "Increment"})
        CHECK(listed.Text.find(member) != std::string::npos);
    CHECK(listed.Text.find("Scope") == std::string::npos);
    const ToolResult_t count = registry.Call("ui_read_viewmodel", R"({"name":"Counter","path":"Count"})");
    CHECK(count.Ok && count.Text == R"({"value":1})");
    const ToolResult_t enabled = registry.Call("ui_read_viewmodel", R"({"name":"Counter","path":"Enabled"})");
    CHECK(enabled.Ok && enabled.Text == R"({"value":true})");
    CHECK(f.Errors.empty());
}

void ClearingALayerBringsBackTheOneUnderIt()
{
    ReloadFixture_t f;
    f.LoadEmbedded();
    ViewStore_t &store = f.Host->ViewStore();
    CHECK(Set(*f.Host, "Counter", ViewLayer_e::Disk, kDiskCounter));
    CHECK(Set(*f.Host, "Counter", ViewLayer_e::Runtime, kRuntimeCounter));
    f.Draw();
    CHECK(Drawn(*f.Host, "Counter", "Label", "Text") == "Runtime");

    CHECK(store.ClearView("Counter", ViewLayer_e::Runtime));
    f.Draw();
    CHECK(ActiveLayer(*f.Host, "Counter") == ViewLayer_e::Disk);
    CHECK(Drawn(*f.Host, "Counter", "Label", "Text") == "Disk");

    CHECK(store.ClearView("Counter", ViewLayer_e::Disk));
    f.Draw();
    CHECK(ActiveLayer(*f.Host, "Counter") == ViewLayer_e::Embedded);
    CHECK(Drawn(*f.Host, "Counter", "Label", "Text") == "Embedded");

    // Clearing a layer that is not there is refused and changes nothing.
    CHECK(!store.ClearView("Counter", ViewLayer_e::Runtime));
    CHECK(ActiveLayer(*f.Host, "Counter") == ViewLayer_e::Embedded);
    CHECK(f.Errors.empty());
}

void ViewsAreAddedAndRemovedAtRuntime()
{
    ReloadFixture_t f;
    f.LoadEmbedded();
    ViewStore_t &store = f.Host->ViewStore();

    // A view that the binary does not embed, created by code while the application runs.
    const char *panel = R"({"Type":"Window","Name":"Panel","Title":"Panel","ShowWhen":"Always","DataContext":"{Binding ViewModel=Counter}",
      "Content":{"Type":"Text","Name":"Total","Text":"{Binding Count, Converter=Format, ConverterParameter='Total {0}'}"}})";
    CHECK(Set(*f.Host, "Panel", ViewLayer_e::Runtime, panel));
    CHECK(f.Host->ViewIds().size() == 2);
    f.Model->Count = 7;
    f.Draw();
    CHECK(Drawn(*f.Host, "Panel", "Total", "Text") == "Total 7");

    // Its only layer removed: the view is gone, the embedded one is untouched.
    CHECK(store.ClearView("Panel", ViewLayer_e::Runtime));
    CHECK(f.Host->FindView("Panel") == nullptr);
    CHECK(f.Host->ViewIds().size() == 1);
    f.Draw();
    CHECK(Drawn(*f.Host, "Counter", "Value", "Text") == "7");
    CHECK(f.Errors.empty());
}

void TypedTextSurvivesAReload()
{
    ReloadFixture_t f;
    f.LoadEmbedded();
    f.Draw();

    // What the user typed in a named control is part of its state: a reload keeps it (the TwoWay binding then writes it to the model).
    {
        ControlState_t typed;
        typed.Set("Text", Value_t("typed by the user"));
        f.Host->FindView("Counter")->FindByName("Edit")->RestoreState(typed);
    }
    CHECK(Set(*f.Host, "Counter", ViewLayer_e::Runtime, kRuntimeCounter));
    ControlState_t after;
    f.Host->FindView("Counter")->FindByName("Edit")->SaveState(after);
    CHECK(after.Find("Text") && after.Find("Text")->AsString() == "typed by the user");
    CHECK(f.Errors.empty());
}

void DiskFolderReloadsTheViewWhileTheApplicationRuns()
{
    ReloadFixture_t f;
    f.LoadEmbedded();
    f.Model->Count = 3;

    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("overlay-ui-runtime-reload-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    auto write = [&](const std::string &text)
    {
        std::ofstream out(dir / "Counter.json", std::ios::binary | std::ios::trunc);
        out << text;
    };

    // The watcher posts its changes to the queue: the test pumps it like the frames of an application would, without holding a frame.
    f.Frame.Release();
    auto pumpUntil = [&](const std::function<bool()> &predicate, std::chrono::milliseconds timeout)
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            f.Queue.RunPending(1000);
            {
                FrameScope_t frame = f.Queue.EnterFrame();
                if (predicate())
                    return true;
            }
            std::this_thread::sleep_for(10ms);
        }
        return false;
    };
    auto layerIs = [&](ViewLayer_e layer) { return ActiveLayer(*f.Host, "Counter") == layer; };

    {
        DiskViewSource_t source(*f.Host, f.Queue, dir);

        write(kDiskCounter);
        CHECK(pumpUntil([&] { return layerIs(ViewLayer_e::Disk); }, 5s));
        {
            FrameScope_t frame = f.Queue.EnterFrame();
            f.Draw();
            CHECK(Drawn(*f.Host, "Counter", "Label", "Text") == "Disk");
            CHECK(Drawn(*f.Host, "Counter", "Value", "Text") == "3");
        }

        // A broken save of the file (an editor writing it half way): ignored, the last good disk view stays.
        write(R"({"Type":"Window","Content":)");
        CHECK(!pumpUntil([&] { return !layerIs(ViewLayer_e::Disk); }, 1500ms));

        // A runtime document is above the disk: a change of the file is applied to its layer without being displayed.
        {
            FrameScope_t frame = f.Queue.EnterFrame();
            CHECK(Set(*f.Host, "Counter", ViewLayer_e::Runtime, kRuntimeCounter));
        }
        std::string disk2 = kDiskCounter;
        disk2.replace(disk2.find("\"Disk\""), 6, "\"Disk 2\"");
        write(disk2);
        CHECK(pumpUntil(
            [&]
            {
                const auto source = f.Host->ViewStore().GetViewSource("Counter", ViewLayer_e::Disk);
                return source && source->Text == disk2;
            },
            5s));
        {
            FrameScope_t frame = f.Queue.EnterFrame();
            CHECK(layerIs(ViewLayer_e::Runtime));
            CHECK(f.Host->ViewStore().ClearView("Counter", ViewLayer_e::Runtime));
            f.Draw();
            CHECK(Drawn(*f.Host, "Counter", "Label", "Text") == "Disk 2");
        }

        // The file removed: back to the embedded view.
        std::filesystem::remove(dir / "Counter.json");
        CHECK(pumpUntil([&] { return layerIs(ViewLayer_e::Embedded); }, 5s));
        source.Stop();
    }

    std::filesystem::remove_all(dir);
    f.Frame = f.Queue.EnterFrame();
    f.Draw();
    CHECK(Drawn(*f.Host, "Counter", "Label", "Text") == "Embedded");
}

} // namespace

int main()
{
    const TestCase_t tests[] = {
        TEST_CASE(EmbeddedViewIsDrawnBoundToItsViewModel),
        TEST_CASE(RuntimeDocumentReplacesTheViewAndKeepsTheModel),
        TEST_CASE(RefusedDocumentChangesNothingAndIsReported),
        TEST_CASE(InjectedDocumentsBindAnyMember),
        TEST_CASE(RuntimeViewWritesAndInvokesWithDefaultOptions),
        TEST_CASE(ClearingALayerBringsBackTheOneUnderIt),
        TEST_CASE(ViewsAreAddedAndRemovedAtRuntime),
        TEST_CASE(TypedTextSurvivesAReload),
        TEST_CASE(DiskFolderReloadsTheViewWhileTheApplicationRuns),
    };
    return RunTests("runtime_reload_test", tests);
}
