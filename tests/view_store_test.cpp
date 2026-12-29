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
#include <OverlayUi/DiagnosticsViewModel.h>
#include <OverlayUi/EmbeddedViews.h>
#include <atomic>
#include <chrono>
#include <thread>
#include <memory>

OVERLAYUI_DECLARE_EMBEDDED_VIEWS(Diagnostics)
using namespace OverlayUi;
using namespace OverlayUi::Tests;
namespace
{
const char *base =
    R"({"Type":"Window","Name":"W","Title":"A","ShowWhen":"Always","Size":[300,200],"Position":[100,80],"Content":{"Type":"TextBox","Name":"Edit","Text":"initial"}})";
const char *other = R"({"Type":"Window","Name":"W","Title":"B","ShowWhen":"Always","Size":[100,100],"Position":[20,20],"Content":{"Type":"TextBox","Name":"Edit","Text":"new"}})";
struct Fixture : QueueFixture_t
{
    ImGuiTestContext_t Context;
    std::unique_ptr<UiHost_t> Host = std::make_unique<UiHost_t>(Queue);
    void Draw()
    {
        Context.RunFrame([&] { Host->Frame(); });
    }
};

void LayersAndAtomicFailure()
{
    Fixture f;
    CHECK(f.Host->AddView("v", base).Ok());
    auto &s = f.Host->ViewStore();
    CHECK(s.GetViewSource("v")->Layer == ViewLayer_e::Embedded);
    CHECK(s.SetView("v", ViewLayer_e::Runtime, other).Ok);
    auto *old = f.Host->FindView("v");
    CHECK(s.SetView("v", ViewLayer_e::Embedded, base).Ok);
    CHECK(f.Host->FindView("v") == old);
    CHECK(s.SetView("v", ViewLayer_e::Disk, base).Ok);
    CHECK(s.GetViewSource("v")->Text == other);
    CHECK(!s.SetView("v", ViewLayer_e::Runtime, "{").Ok);
    CHECK(!s.SetView("v", ViewLayer_e::Runtime, R"({"Type":"unknown"})").Ok);
    CHECK(f.Host->FindView("v") == old && s.GetViewSource("v")->Text == other);
    CHECK(s.ClearView("v", ViewLayer_e::Runtime));
    CHECK(s.GetViewSource("v")->Layer == ViewLayer_e::Disk);
    CHECK(s.ClearView("v", ViewLayer_e::Disk));
    CHECK(s.GetViewSource("v")->Layer == ViewLayer_e::Embedded);
    CHECK(s.ClearView("v", ViewLayer_e::Embedded));
    CHECK(!s.GetViewSource("v") && !f.Host->FindView("v"));
}

void NamedState()
{
    Fixture f;
    auto &s = f.Host->ViewStore();
    CHECK(s.SetView("v", ViewLayer_e::Embedded, base).Ok);
    f.Draw();
    auto *v   = f.Host->FindView("v");
    auto rect = v->Root().LastRect();
    ControlState_t edit;
    edit.Set("Text", Value_t("typed"));
    v->FindByName("Edit")->RestoreState(edit);
    CHECK(s.SetView("v", ViewLayer_e::Runtime, other).Ok);
    v = f.Host->FindView("v");
    ControlState_t saved;
    v->FindByName("Edit")->SaveState(saved);
    CHECK(saved.Find("Text") && saved.Find("Text")->AsString() == "typed");
    f.Draw();
    const auto after = v->Root().LastRect();
    CHECK(after.Min.x == rect.Min.x && after.Min.y == rect.Min.y);
    CHECK(after.Width() == rect.Width() && after.Height() == rect.Height());
    ControlState_t hidden;
    hidden.Set("Visible", Value_t(false));
    v->Root().RestoreState(hidden);
    CHECK(s.ClearView("v", ViewLayer_e::Runtime));
    ControlState_t visibility;
    f.Host->FindView("v")->Root().SaveState(visibility);
    CHECK(visibility.Find("Visible") && !visibility.Find("Visible")->AsBool(true));
}

void UnnamedStateIsNotTransferred()
{
    Fixture f;
    auto &s         = f.Host->ViewStore();
    const char *doc = R"({"Type":"Window","Title":"U","ShowWhen":"Always","Content":{"Type":"TextBox","Text":"initial"}})";
    CHECK(s.SetView("u", ViewLayer_e::Embedded, doc).Ok);
    ControlState_t typed;
    typed.Set("Text", Value_t("unsaved"));
    f.Host->FindView("u")->Root().Children()[0]->RestoreState(typed);
    CHECK(s.SetView("u", ViewLayer_e::Runtime, doc).Ok);
    ControlState_t after;
    f.Host->FindView("u")->Root().Children()[0]->SaveState(after);
    CHECK(!after.Find("Text"));
    CHECK(s.ClearView("u", ViewLayer_e::Runtime));
    ControlState_t lower;
    f.Host->FindView("u")->Root().Children()[0]->SaveState(lower);
    CHECK(!lower.Find("Text"));
}

void NamedTabState()
{
    Fixture f;
    const char *first =
        R"({"Type":"Window","Name":"W","Title":"Tabs","ShowWhen":"Always","Content":{"Type":"TabControl","Name":"Tabs","SelectedIndex":1,"Children":[{"Type":"TabItem","Header":"One"},{"Type":"TabItem","Header":"Two"}]}})";
    const char *second =
        R"({"Type":"Window","Name":"W","Title":"Tabs","ShowWhen":"Always","Content":{"Type":"TabControl","Name":"Tabs","SelectedIndex":0,"Children":[{"Type":"TabItem","Header":"One"},{"Type":"TabItem","Header":"Two"}]}})";
    auto &s = f.Host->ViewStore();
    CHECK(s.SetView("v", ViewLayer_e::Embedded, first).Ok);
    for (int i = 0; i < 4; ++i)
        f.Draw();
    ControlState_t before;
    f.Host->FindView("v")->FindByName("Tabs")->SaveState(before);
    CHECK(before.Find("SelectedIndex") && before.Find("SelectedIndex")->AsInt() == 1);
    CHECK(s.SetView("v", ViewLayer_e::Runtime, second).Ok);
    CHECK(s.SetView("v", ViewLayer_e::Runtime, second).Ok); // No frame between replacements.
    for (int i = 0; i < 4; ++i)
        f.Draw();
    ControlState_t after;
    f.Host->FindView("v")->FindByName("Tabs")->SaveState(after);
    CHECK(after.Find("SelectedIndex") && after.Find("SelectedIndex")->AsInt() == 1);
}

struct CommandModel : ViewModel_t
{
    explicit CommandModel(UiHost_t &host)
    {
        Command("Replace", [&host, this] { called = host.ViewStore().SetView("v", ViewLayer_e::Runtime, other).Ok; });
    }
    bool called = false;
};
void ReplacementFromCommand()
{
    Fixture f;
    auto model = std::make_shared<CommandModel>(*f.Host);
    CHECK(f.Host->ViewModels().Register("Main", model));
    CHECK(
        f.Host
            ->AddView(
                "v",
                R"({"Type":"Window","Name":"W","Title":"A","ShowWhen":"Always","Size":[300,200],"DataContext":"{Binding ViewModel=Main}","Content":{"Type":"Button","Name":"Go","Text":"Go","Command":"{Binding Replace}"}})")
            .Ok());
    f.Draw();
    const auto point = f.Host->FindView("v")->FindByName("Go")->LastRect().Center();
    ImGui::GetIO().AddMousePosEvent(point.x, point.y);
    f.Draw();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    f.Draw();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    f.Draw();
    CHECK(model->called);
    CHECK(f.Host->ViewStore().GetViewSource("v")->Layer == ViewLayer_e::Runtime);
    f.Draw();
}

std::atomic<bool> drawing{false};

void AnyLayerBindsAnyMember()
{
    Fixture f;
    auto model = std::make_shared<ViewModel_t>();
    int value = 3, calls = 0;
    ViewModel_t child;
    child.Property("Value", &value);
    child.Command("Run", [&] { ++calls; });
    ViewModel_t *selected = nullptr;
    model->Child("Selected", [&] { return selected; });
    std::vector<int> items{1};
    model->List(
        "Items",
        &items,
        [&](int &)
        {
            auto item = std::make_shared<ViewModel_t>();
            item->Command("Run", [&] { ++calls; });
            return item;
        },
        [](int item) { return item; });
    model->Property("Title", [] { return "public"; });
    CHECK(f.Host->ViewModels().Register("Main", model));
    auto &store         = f.Host->ViewStore();
    const char *command = R"({"Type":"Button","DataContext":"{Binding ViewModel=Main}","Command":"{Binding Selected.Run}"})";
    selected            = &child;
    CHECK(store.SetView("scope", ViewLayer_e::Embedded, command).Ok);
    // Every layer binds the same members the same way: the command of a member is bound whatever the layer.
    CHECK(store.SetView("scope", ViewLayer_e::Runtime, command).Ok);
    CHECK(store.SetView("read", ViewLayer_e::Runtime, R"({"Type":"Text","Text":"{Binding Title, ViewModel=Main}"})").Ok);
    CHECK(store.SetView("child", ViewLayer_e::Runtime, R"({"Type":"Text","DataContext":"{Binding ViewModel=Main}","Text":"{Binding Selected.Value}"})").Ok);
    const char *write = R"({"Type":"TextBox","DataContext":"{Binding ViewModel=Main}","Text":"{Binding Selected.Value, Mode=TwoWay}"})";
    CHECK(store.SetView("write", ViewLayer_e::Runtime, write).Ok);
    const char *templated =
        R"({"Type":"ItemsControl","DataContext":"{Binding ViewModel=Main}","Items":"{Binding Items}","ItemTemplate":{"Type":"Button","Command":"{Binding Run}"}})";
    CHECK(store.SetView("template", ViewLayer_e::Disk, templated).Ok);
    CHECK(store.SetView("list", ViewLayer_e::Runtime, templated).Ok);
    items.clear();
    CHECK(store.SetView("template", ViewLayer_e::Runtime, templated).Ok);
    items.push_back(2);
    auto list = model->Get("Items").Value.AsList();
    CHECK(list && list->Count() == 1);
    auto item = list->At(0);
    CHECK(Path_t::Parse("Run").Path.Resolve(item).Status == PathStatus_e::Ok);
    CHECK(child.Describe().find("Scope") == std::string::npos);
    CHECK(store.SetView("fallback", ViewLayer_e::Disk, command).Ok);
    CHECK(store.SetView("fallback", ViewLayer_e::Runtime, base).Ok);
    auto commandRef = child.Get("Run").Value.AsCommand();
    CHECK(commandRef && commandRef->Execute(Value_t()) == Status_e::Ok && calls == 1);
    CHECK(store.ClearView("fallback", ViewLayer_e::Runtime));
    CHECK(store.GetViewSource("fallback")->Layer == ViewLayer_e::Disk);
    selected = nullptr;
    CHECK(store.SetView("late", ViewLayer_e::Runtime, command).Ok);
    auto path = Path_t::Parse("Selected.Run").Path;
    CHECK(path.Resolve(Value_t::FromViewModel(model.get())).Status == PathStatus_e::NullValue);
    selected             = &child;
    auto resolvedCommand = path.Resolve(Value_t::FromViewModel(model.get()));
    CHECK(resolvedCommand.Ok() && resolvedCommand.Value.Type() == ValueType_e::Command);
    BindingContext_t context(Value_t::FromViewModel(model.get()));
    auto dynamicCommand = Bound_t<Value_t>::FromString("{Binding Selected.Run}", nullptr);
    CHECK(dynamicCommand.Ok && dynamicCommand.Bound.Get(context).Type() == ValueType_e::Command);
    auto dynamicWrite = Bound_t<int>::FromString("{Binding Selected.Value, Mode=TwoWay}", nullptr);
    CHECK(dynamicWrite.Ok);
    CHECK(dynamicWrite.Bound.Set(context, 9) == BoundSetStatus_e::Ok && value == 9);
    CHECK(store.SetView("scope", ViewLayer_e::Runtime, base).Ok);
    CHECK(store.ClearView("scope", ViewLayer_e::Runtime));
    CHECK(store.GetViewSource("scope")->Layer == ViewLayer_e::Embedded);
}
std::atomic<bool> started{false};
std::atomic<bool> finished{false};
std::atomic<bool> completedDuringDraw{false};
class BlockingControl : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<BlockingControl> &) {}

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        drawing = true;
        while (!started.load())
            std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        completedDuringDraw = finished.load();
    }
};
void ConcurrentAndThousand()
{
    Fixture f;
    CHECK(f.Host->Controls().Register<BlockingControl>("Blocking"));
    auto &s = f.Host->ViewStore();
    CHECK(s.SetView("v", ViewLayer_e::Embedded, R"({"Type":"Window","Name":"W","Title":"X","ShowWhen":"Always","Content":{"Type":"Blocking"}})").Ok);
    f.Frame.Release();
    drawing             = false;
    started             = false;
    finished            = false;
    completedDuringDraw = false;
    bool ok             = false;
    std::thread worker(
        [&]
        {
            while (!drawing.load())
                std::this_thread::yield();
            started  = true;
            ok       = s.SetView("v", ViewLayer_e::Runtime, base).Ok;
            finished = true;
        });
    f.Draw();
    worker.join();
    CHECK(ok && !completedDuringDraw);
    for (int i = 0; i < 1000; ++i)
        CHECK(s.SetView("v", ViewLayer_e::Runtime, i % 2 ? base : other).Ok);
    f.Frame = f.Queue.EnterFrame();
}
void DiagnosticView()
{
    Fixture f;
    auto model = std::make_shared<DiagnosticsViewModel_t>(*f.Host);
    CHECK(f.Host->ViewModels().Register("Diagnostics", model));
    auto embedded = GetEmbeddedViews_Diagnostics().Views();
    CHECK(embedded.size() == 1);
    CHECK(f.Host->AddView("Diagnostics", embedded[0].Content).Ok());
    f.Host->RequestOpen(true);
    f.Draw();
    auto tree = f.Host->DumpViewTree("Diagnostics");
    CHECK(tree && tree->Name == "Diagnostics" && tree->LastDrawnFrame >= 0);
}
void BindingDiagnostics()
{
    Fixture f;
    CHECK(f.Host->AddView("broken", R"({"Type":"Window","Title":"Test","ShowWhen":"Always","Content":{"Type":"Text","Text":"{Binding ViewModel=Missing}"}})").Ok());
    f.Draw();
    f.Draw();
    f.Draw();
    const auto errors = f.Host->Diagnostics().Entries();
    CHECK(errors.size() == 1 && errors[0].Kind == DiagnosticKind_e::Binding);
    CHECK(errors[0].ViewId == "broken" && errors[0].Pointer == "/Content/Text");
}
void DiagnosticsBasics()
{
    Diagnostics_t journal(2);
    journal.Record(DiagnosticKind_e::Binding, "v", "/Text", "failure");
    journal.Record(DiagnosticKind_e::Binding, "v", "/Text", "failure");
    CHECK(journal.Entries().size() == 1);
    journal.Record(DiagnosticKind_e::Load, "v", "/a", "one");
    journal.Record(DiagnosticKind_e::Load, "v", "/b", "two");
    CHECK(journal.Entries().size() == 2 && journal.Entries()[0].Pointer == "/a");
    journal.Record(DiagnosticKind_e::Load, "other", "/c", "three");
    journal.Record(DiagnosticKind_e::Load, "other", "/d", "four");
    CHECK(journal.Entries().size() == 2);
    const auto latest = journal.LastErrors();
    CHECK(latest.size() == 2);
    CHECK(latest[1].ViewId == "v" && latest[1].Pointer == "/b");
    Fixture f;
    auto model        = std::make_shared<ViewModel_t>();
    std::string label = "resolved text";
    bool visible      = false;
    model->Property("Label", &label);
    model->Property("Visible", &visible);
    f.Host->ViewModels().Register("Probe", model);
    CHECK(
        f.Host
            ->AddView(
                "bound",
                R"({"Type":"Window","ShowWhen":"Always","DataContext":"{Binding ViewModel=Probe}","Visible":"{Binding Visible}","Content":{"Type":"Text","Text":"{Binding Label}"}})")
            .Ok());
    auto descriptions = f.Host->DescribeViews();
    CHECK(descriptions.size() == 1 && descriptions[0].Status == ViewStatus_e::Hidden);
    visible      = true;
    descriptions = f.Host->DescribeViews();
    CHECK(descriptions[0].Status == ViewStatus_e::Displayed);
    auto resolved   = f.Host->DumpViewTree("bound");
    bool foundBound = false;
    for (const auto &property : resolved->Children[0].Properties)
        if (property.Name == "Text")
            foundBound = property.IsBound && property.Value.AsString() == label;
    CHECK(foundBound);
    CHECK(f.Host->RemoveView("bound"));
    CHECK(f.Host->AddView("v", base).Ok());
    CHECK(!f.Host->ViewStore().SetView("v", ViewLayer_e::Runtime, "{").Ok);
    auto views = f.Host->DescribeViews();
    CHECK(views.size() == 1 && views[0].ActiveLayer == ViewLayer_e::Embedded && views[0].LastError);
    f.Draw();
    auto tree = f.Host->DumpViewTree("v");
    CHECK(tree && tree->Type == "Window" && tree->Name == "W" && tree->LastDrawnFrame >= 0);
    CHECK(tree->Children.size() == 1 && tree->Children[0].Type == "TextBox" && tree->Children[0].Name == "Edit");
    CHECK(tree->LastRect.Width() > 0 && tree->LastRect.Height() > 0);
    bool foundText = false;
    for (const auto &property : tree->Children[0].Properties)
        if (property.Name == "Text")
            foundText = property.Value.AsString() == "initial";
    CHECK(foundText);
}
const TestCase_t tests[] = {
    TEST_CASE(DiagnosticsBasics),
    TEST_CASE(DiagnosticView),
    TEST_CASE(BindingDiagnostics),
    TEST_CASE(LayersAndAtomicFailure),
    TEST_CASE(NamedState),
    TEST_CASE(UnnamedStateIsNotTransferred),
    TEST_CASE(NamedTabState),
    TEST_CASE(ReplacementFromCommand),
    TEST_CASE(AnyLayerBindsAnyMember),
    TEST_CASE(ConcurrentAndThousand)};
} // namespace
int main()
{
    return RunTests("view_store_test", tests);
}
