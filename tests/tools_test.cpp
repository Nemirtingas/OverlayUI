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
#include <OverlayUi/Tools.h>
#include <OverlayUi/UiHost.h>
#include <memory>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <chrono>
#include <vector>
using namespace OverlayUi;
using namespace OverlayUi::Tests;

int main()
{
    QueueFixture_t fixture;
    UiHost_t host(fixture.Queue);
    auto model  = std::make_shared<ViewModel_t>();
    int visible = 7, secret = 42;
    std::vector<int> values(10000, 3), empty;
    CHECK(model->Property("Visible", &visible));
    CHECK(model->Property("Secret", &secret));
    CHECK(model->List("Values", &values));
    CHECK(model->List("Empty", &empty));
    ViewModel_t prototype;
    CHECK(prototype.Property("Visible", &visible));
    CHECK(prototype.Property("Secret", &secret));
    CHECK(model->SetMemberSchema("Empty", prototype));
    std::vector<int> objects;
    CHECK(model->List(
        "Objects",
        &objects,
        [](int &item)
        {
            auto vm = std::make_shared<ViewModel_t>();
            vm->Property("Visible", &item);
            return vm;
        },
        [](const int &item) { return item; },
        prototype));
    ViewModel_t *selected = nullptr;
    CHECK(model->Child("Selected", [&] { return selected; }, prototype));
    CHECK(model->Describe().find("\"Members\"") != std::string::npos);
    CHECK(host.ViewModels().Register("Test", model));
    CHECK(host.AddView("test", R"({"Type":"Window","Title":"Test"})").Ok());
    host.Diagnostics().Record(DiagnosticKind_e::Load, "test", "/Secret", "Secret");
    ToolRegistry_t registry;
    CHECK(RegisterUiTools(host, registry));
    CHECK(registry.Tools().size() == 10);
    CHECK(!RegisterUiTools(host, registry));
    ToolRegistry_t standalone;
    CHECK(standalone.Add("example", "example", "{}", [](std::string_view) -> ToolResult_t { return {true, "{}"}; }));
    CHECK(!standalone.Add("example", "duplicate", "{}", [](std::string_view) -> ToolResult_t { return {true, "{}"}; }));
    CHECK(standalone.Call("example", "{}").Ok);
    for (const auto &tool : registry.Tools())
        CHECK(!registry.Call(tool.Name, "[").Ok);
    CHECK(!registry.Call("missing", "{}").Ok);
    CHECK(registry.Call("ui_list_views", "{}").Ok);
    CHECK(registry.Call("ui_get_view", R"({"id":"test","layer":"Embedded"})").Ok);
    CHECK(host.AddView("public", R"({"Type":"Window","DataContext":"{Binding ViewModel=Test}","Content":{"Type":"Text","Text":"{Binding Visible}"}})").Ok());
    CHECK(host.AddView("private", R"({"Type":"Window","DataContext":"{Binding ViewModel=Test}","Content":{"Type":"Text","Text":"{Binding Secret}"}})").Ok());
    CHECK(registry.Call("ui_get_view", R"({"id":"public"})").Ok);
    auto source = registry.Call("ui_get_view", R"({"id":"private"})");
    CHECK(source.Ok && source.Text.find("Secret") != std::string::npos);
    auto privateTree = registry.Call("ui_view_tree", R"({"id":"private"})");
    CHECK(privateTree.Ok && privateTree.Text.find("42") != std::string::npos);
    auto tree = registry.Call("ui_view_tree", R"({"id":"test"})");
    CHECK(tree.Ok && tree.Text.find("lastDrawnFrame") != std::string::npos && tree.Text.find("rect") != std::string::npos);
    CHECK(registry.Call("ui_list_controls", R"({"offset":1,"limit":1})").Ok);
    auto schema = registry.Call("ui_list_viewmodels", "{}");
    CHECK(
        schema.Ok && schema.Text.find("Secret") != std::string::npos && schema.Text.find("Scope") == std::string::npos && schema.Text.find("Visible") != std::string::npos &&
        schema.Text.find("Empty") != std::string::npos && schema.Text.find("Selected") != std::string::npos);
    const auto firstVisible  = schema.Text.find("Visible");
    const auto secondVisible = schema.Text.find("Visible", firstVisible + 1);
    CHECK(secondVisible != std::string::npos && schema.Text.find("Visible", secondVisible + 1) != std::string::npos);
    auto page = registry.Call("ui_read_viewmodel", R"({"name":"Test","path":"Values","offset":9990,"limit":5})");
    CHECK(page.Ok && page.Text.size() < 1000 && page.Text.find("10000") != std::string::npos);
    auto secretRead = registry.Call("ui_read_viewmodel", R"({"name":"Test","path":"Secret"})");
    CHECK(secretRead.Ok && secretRead.Text.find("42") != std::string::npos);
    selected = &prototype;
    CHECK(registry.Call("ui_read_viewmodel", R"({"name":"Test","path":"Selected.Visible"})").Ok);
    CHECK(registry.Call("ui_read_viewmodel", R"({"name":"Test","path":"Selected.Secret"})").Ok);
    CHECK(!registry.Call("ui_list_views", R"({"limit":-1})").Ok);
    CHECK(!registry.Call("ui_list_views", R"({"limit":101})").Ok);
    CHECK(!registry.Call("ui_list_views", R"({"unexpected":1})").Ok);
    CHECK(!registry.Call("ui_get_view", R"({"id":"test","layer":"invalid"})").Ok);
    CHECK(!registry.Call("ui_view_tree", R"({"id":"missing"})").Ok);
    CHECK(!registry.Call("ui_read_viewmodel", R"({"name":"Test","path":"["})").Ok);
    host.Diagnostics().Record(DiagnosticKind_e::Load, "bad", "/Content/Text", "invalid binding document");
    auto diagnostics = registry.Call("ui_diagnostics", "{}");
    CHECK(diagnostics.Ok && diagnostics.Text.find("/Content/Text") != std::string::npos && diagnostics.Text.find("invalid binding document") != std::string::npos);
    CHECK(!registry.Call("ui_set_view", "{}").Ok);

    // Styles, read only: no sheet yet, then the one the application set; the declarations and the fonts for an author.
    auto noSheet = registry.Call("ui_get_styles", "{}");
    CHECK(noSheet.Ok && noSheet.Text == R"({"sheet":null})");
    CHECK(host.SetGlobalStyles(R"({"Button":{"Button":"#2d4f8a"},"*":{"FrameRounding":3}})").Ok());
    auto sheet = registry.Call("ui_get_styles", "{}");
    CHECK(sheet.Ok && sheet.Text.find("#2d4f8a") != std::string::npos && sheet.Text.find("Button") < sheet.Text.find("FrameRounding"));
    auto properties = registry.Call("ui_list_style_properties", "{}");
    CHECK(properties.Ok && properties.Text.find("\"InputTextCursor\"") != std::string::npos && properties.Text.find("\"fonts\":[]") != std::string::npos);
    CHECK(!registry.Call("ui_set_styles", R"({"sheet":{}})").Ok); // Not registered without AllowWrite.

    // Paths: without an override folder, nothing to report.
    auto noPaths = registry.Call("ui_get_paths", "{}");
    CHECK(noPaths.Ok && noPaths.Text.find(R"("directory":null)") != std::string::npos && noPaths.Text.find(R"("canSave":false)") != std::string::npos);
    UiToolsOptions_t writeOptions;
    writeOptions.AllowWrite = true;
    ToolRegistry_t writable;
    CHECK(RegisterUiTools(host, writable, writeOptions));
    CHECK(!writable.Call("ui_save_view", R"({"id":"new"})").Ok);
    CHECK(writable.Call("ui_set_view", R"({"id":"new","document":{"Type":"Window","Title":"New"}})").Ok);
    CHECK(writable.Call("ui_patch_view", R"({"id":"new","patch":[{"op":"replace","path":"/Title","value":"Changed"}]})").Ok);
    // The members of a document keep their order: the rules of the Styles of a view cascade by document order.
    CHECK(writable.Call("ui_set_view", R"({"id":"ordered","document":{"Type":"Window","Styles":{"Window":{"Text":"#ff0000"},"*":{"Text":"#00ff00"}}}})").Ok);
    auto ordered = host.ViewStore().GetViewSource("ordered");
    CHECK(ordered && ordered->Text.find("Window\":{") < ordered->Text.find("*"));
    CHECK(writable.Call("ui_remove_view", R"({"id":"ordered"})").Ok);
    auto before = host.ViewStore().GetViewSource("new");
    CHECK(before && before->Text.find("Changed") != std::string::npos);
    CHECK(!writable.Call("ui_patch_view", R"({"id":"new","patch":[{"op":"remove","path":"/missing"}]})").Ok);
    auto after = host.ViewStore().GetViewSource("new");
    CHECK(after && before && after->Text == before->Text);
    // A runtime document binds any member; the answer is a plain ok.
    auto bound =
        writable.Call("ui_set_view", R"({"id":"new","document":{"Type":"Window","DataContext":"{Binding ViewModel=Test}","Content":{"Type":"Text","Text":"{Binding Secret}"}}})");
    CHECK(bound.Ok && bound.Text.find(R"("ok":true)") != std::string::npos);
    auto patched = writable.Call("ui_patch_view", R"({"id":"new","patch":[{"op":"replace","path":"/Content/Text","value":"{Binding Secret}"}]})");
    CHECK(patched.Ok && patched.Text.find(R"("ok":true)") != std::string::npos);
    CHECK(writable.Call("ui_set_overlay_open", R"({"open":true})").Ok && host.IsOpenRequested());
    CHECK(writable.Call("ui_remove_view", R"({"id":"new"})").Ok);
    CHECK(!host.ViewStore().GetViewSource("new"));
    CHECK(writable.Tools().size() == 17);

    // A part of a view: the node at a pointer or the control with a Name, outlined below a depth; the answer carries the revision it was read from.
    auto revisionOf = [](const std::string &text) -> uint64_t
    {
        const auto at = text.find(R"("revision":)");
        return at == std::string::npos ? 0 : std::stoull(text.substr(at + 11));
    };
    CHECK(writable
              .Call(
                  "ui_set_view",
                  R"({"id":"parts","document":{"Type":"Window","Name":"Main","Title":"Parts","Content":{"Type":"StackPanel","Children":[)"
                  R"({"Type":"Text","Name":"Heading","Text":"Hello"},{"Type":"Button","Name":"Send","Text":"Go"},)"
                  R"({"Type":"StackPanel","Name":"Inner","Children":[{"Type":"Text","Name":"Deep","Text":"Bottom"}]}]}}})")
              .Ok);
    auto whole = writable.Call("ui_get_view", R"({"id":"parts"})");
    CHECK(whole.Ok && whole.Text.find(R"("source")") != std::string::npos && revisionOf(whole.Text) != 0);
    const uint64_t partsRevision = revisionOf(whole.Text);
    auto byPointer               = writable.Call("ui_get_view", R"({"id":"parts","pointer":"/Content/Children/1"})");
    CHECK(byPointer.Ok && byPointer.Text.find(R"("pointer":"/Content/Children/1")") != std::string::npos && byPointer.Text.find(R"("Text":"Go")") != std::string::npos);
    CHECK(byPointer.Text.find("Hello") == std::string::npos && byPointer.Text.find(R"("source")") == std::string::npos);
    auto byName = writable.Call("ui_get_view", R"({"id":"parts","name":"Deep"})");
    CHECK(byName.Ok && byName.Text.find(R"("pointer":"/Content/Children/2/Children/0")") != std::string::npos && byName.Text.find("Bottom") != std::string::npos);
    CHECK(revisionOf(byName.Text) == partsRevision);
    auto outline = writable.Call("ui_get_view", R"({"id":"parts","depth":1})");
    CHECK(outline.Ok && outline.Text.find(R"("$pointer":"/Content/Children/1")") != std::string::npos && outline.Text.find(R"("Name":"Send")") != std::string::npos);
    CHECK(outline.Text.find("\"Go\"") == std::string::npos && outline.Text.find("Bottom") == std::string::npos && outline.Text.find("Parts") != std::string::npos);
    auto flat = writable.Call("ui_get_view", R"({"id":"parts","depth":0})");
    CHECK(flat.Ok && flat.Text.find(R"("$pointer":"/Content")") != std::string::npos && flat.Text.find("Heading") == std::string::npos);
    CHECK(!writable.Call("ui_get_view", R"({"id":"parts","name":"Missing"})").Ok);
    CHECK(!writable.Call("ui_get_view", R"({"id":"parts","pointer":"/Content/Nope"})").Ok);
    CHECK(!writable.Call("ui_get_view", R"({"id":"parts","pointer":"Content"})").Ok);
    CHECK(!writable.Call("ui_get_view", R"({"id":"parts","pointer":"/Content","name":"Send"})").Ok);
    CHECK(!writable.Call("ui_get_view", R"({"id":"parts","depth":-1})").Ok);

    // A patch limited to one control, by name or pointer: its paths are relative to that node.
    auto renamed = writable.Call("ui_patch_view", R"({"id":"parts","name":"Send","patch":[{"op":"replace","path":"/Text","value":"Send now"}]})");
    CHECK(renamed.Ok && revisionOf(renamed.Text) > partsRevision);
    auto partsSource = host.ViewStore().GetViewSource("parts");
    CHECK(partsSource && partsSource->Text.find("Send now") != std::string::npos && partsSource->Text.find("Hello") != std::string::npos);
    CHECK(writable.Call("ui_patch_view", R"({"id":"parts","pointer":"/Content/Children/0","patch":[{"op":"replace","path":"/Text","value":"Hi"}]})").Ok);
    // A stale revision is refused and changes nothing; the current one is accepted.
    auto beforeStale = host.ViewStore().GetViewSource("parts");
    auto stale       = writable.Call("ui_patch_view", R"({"id":"parts","revision":)" + std::to_string(partsRevision) + R"(,"patch":[{"op":"remove","path":"/Title"}]})");
    CHECK(!stale.Ok && stale.Text.find("Revision mismatch") != std::string::npos);
    CHECK(!writable.Call("ui_set_view", R"({"id":"parts","revision":)" + std::to_string(partsRevision) + R"(,"document":{"Type":"Window"}})").Ok);
    auto afterStale = host.ViewStore().GetViewSource("parts");
    CHECK(beforeStale && afterStale && beforeStale->Text == afterStale->Text && beforeStale->Revision == afterStale->Revision);
    CHECK(writable
              .Call(
                  "ui_patch_view",
                  R"({"id":"parts","revision":)" + std::to_string(afterStale->Revision) + R"(,"name":"Main","patch":[{"op":"replace","path":"/Title","value":"Renamed"}]})")
              .Ok);
    // A failed operation (here a test) or a path that is not a pointer changes nothing.
    auto failedTest = writable.Call("ui_patch_view", R"({"id":"parts","name":"Send","patch":[{"op":"test","path":"/Text","value":"Other"},{"op":"remove","path":"/Text"}]})");
    CHECK(!failedTest.Ok && failedTest.Text.find("Patch failed") != std::string::npos);
    CHECK(!writable.Call("ui_patch_view", R"({"id":"parts","name":"Send","patch":[{"op":"replace","path":"Text","value":"x"}]})").Ok);
    CHECK(!writable.Call("ui_patch_view", R"({"id":"parts","name":"Missing","patch":[]})").Ok);
    auto finalParts = host.ViewStore().GetViewSource("parts");
    CHECK(finalParts && finalParts->Text.find("Send now") != std::string::npos && finalParts->Text.find("Renamed") != std::string::npos);
    CHECK(writable.Call("ui_remove_view", R"({"id":"parts"})").Ok);

    // Styles, written: replaced atomically, refused with the pointers of the errors (the current sheet stays), cleared.
    CHECK(writable.Call("ui_set_styles", R"({"sheet":{"Text":{"Text":"#00ff00"}}})").Ok);
    CHECK(host.GlobalStylesSource().find("#00ff00") != std::string::npos);
    const auto keptSheet = host.GlobalStyles();
    auto refusedSheet    = writable.Call("ui_set_styles", R"({"sheet":{"Text":{"Text":"green","NoSuchStyle":1}}})");
    CHECK(!refusedSheet.Ok && refusedSheet.Text.find("/Text/Text") != std::string::npos && refusedSheet.Text.find("/Text/NoSuchStyle") != std::string::npos);
    CHECK(host.GlobalStyles() == keptSheet);
    CHECK(!writable.Call("ui_set_styles", R"({"sheet":[]})").Ok);

    // One rule by its selector; a patch of the sheet, refused as a whole (the current sheet stays) when the result is not a valid sheet.
    CHECK(writable.Call("ui_set_styles", R"({"sheet":{"Button":{"Button":"#2d4f8a"},"*":{"FrameRounding":3}}})").Ok);
    auto rule = writable.Call("ui_get_styles", R"({"selector":"*"})");
    CHECK(rule.Ok && rule.Text.find(R"("index":1)") != std::string::npos && rule.Text.find("FrameRounding") != std::string::npos && rule.Text.find("#2d4f8a") == std::string::npos);
    auto noRule = writable.Call("ui_get_styles", R"({"selector":"Missing"})");
    CHECK(!noRule.Ok && noRule.Text.find("Button") != std::string::npos);
    CHECK(
        writable
            .Call("ui_patch_styles", R"({"patch":[{"op":"add","path":"/Button.danger","value":{"Button":"#8a2d2d"}},{"op":"replace","path":"/Button/Button","value":"#3a63a8"}]})")
            .Ok);
    CHECK(host.GlobalStylesSource().find("#3a63a8") != std::string::npos && host.GlobalStylesSource().find("FrameRounding") < host.GlobalStylesSource().find("Button.danger"));
    const auto patchedSheet = host.GlobalStyles();
    auto badPatch           = writable.Call("ui_patch_styles", R"({"patch":[{"op":"replace","path":"/Button/Button","value":"green"}]})");
    CHECK(!badPatch.Ok && badPatch.Text.find("/Button/Button") != std::string::npos && host.GlobalStyles() == patchedSheet);
    auto missingPatch = writable.Call("ui_patch_styles", R"({"patch":[{"op":"remove","path":"/Missing"}]})");
    CHECK(!missingPatch.Ok && missingPatch.Text.find("Patch failed") != std::string::npos && host.GlobalStyles() == patchedSheet);
    CHECK(!writable.Call("ui_save_styles", "{}").Ok); // Not registered without AllowSave.
    CHECK(writable.Call("ui_clear_styles", "{}").Ok && !host.GlobalStyles() && host.GlobalStylesSource().empty());
    namespace fs = std::filesystem;
    auto dir     = fs::temp_directory_path() / ("overlay-ui-tools-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    UiToolsOptions_t saveOptions;
    saveOptions.AllowWrite        = true;
    saveOptions.AllowSave         = true;
    saveOptions.OverrideDirectory = dir.u8string();
    saveOptions.OverrideLoaded    = true;
    saveOptions.OverrideHotReload = true;
    ToolRegistry_t saving;
    CHECK(RegisterUiTools(host, saving, saveOptions));
    CHECK(saving.Tools().size() == 19);

    // Paths: the folder, what the host does with it, the files of a view and of the theme; an unsafe id is refused.
    auto paths = saving.Call("ui_get_paths", R"({"id":"Menu"})");
    CHECK(paths.Ok && paths.Text.find(dir.generic_u8string() + "/Menu.json") != std::string::npos && paths.Text.find(dir.generic_u8string() + "/Styles.json") != std::string::npos);
    CHECK(
        paths.Text.find(R"("exists":true)") != std::string::npos && paths.Text.find(R"("loaded":true)") != std::string::npos &&
        paths.Text.find(R"("hotReload":true)") != std::string::npos && paths.Text.find(R"("canSave":true)") != std::string::npos);
    CHECK(!saving.Call("ui_get_paths", R"({"id":"../escape"})").Ok);
    CHECK(!saving.Call("ui_get_paths", R"({"id":"Styles"})").Ok);
    CHECK(!saving.Call("ui_save_view", R"({"id":"../escape"})").Ok);
    CHECK(!saving.Call("ui_save_view", R"({"id":"x\\y"})").Ok);
    CHECK(saving.Call("ui_set_view", R"({"id":"saved","document":{"Type":"Window","Title":"Saved"}})").Ok);
    CHECK(saving.Call("ui_save_view", R"({"id":"saved"})").Ok);
    ToolResult_t saveResult;
    for (int i = 0; i < 500; ++i)
    {
        fixture.Queue.RunPending(1000);
        saveResult = saving.Call("ui_save_view", R"({"id":"saved"})");
        if (saveResult.Ok && saveResult.Text.find("saved") != std::string::npos)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(saveResult.Ok && saveResult.Text.find("saved") != std::string::npos);
    CHECK(fs::exists(dir / "saved.json"));
    CHECK(host.ViewStore().GetViewSource("saved", ViewLayer_e::Disk));
    CHECK(!host.ViewStore().GetViewSource("saved", ViewLayer_e::Runtime));
    CHECK(saving.Call("ui_set_view", R"({"id":"race","document":{"Type":"Window","Title":"Old"}})").Ok);
    CHECK(saving.Call("ui_save_view", R"({"id":"race"})").Ok);
    CHECK(saving.Call("ui_set_view", R"({"id":"race","document":{"Type":"Window","Title":"New"}})").Ok);
    for (int i = 0; i < 500; ++i)
    {
        fixture.Queue.RunPending(1000);
        auto status = saving.Call("ui_save_view", R"({"id":"race"})");
        if (!status.Ok && status.Text == "Runtime changed during save")
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    auto raceRuntime = host.ViewStore().GetViewSource("race", ViewLayer_e::Runtime);
    auto raceDisk    = host.ViewStore().GetViewSource("race", ViewLayer_e::Disk);
    CHECK(raceRuntime && raceRuntime->Text.find("New") != std::string::npos);
    CHECK(raceDisk && raceDisk->Text.find("Old") != std::string::npos);

    // The global sheet saved to Styles.json of the override folder (pretty printed), then read back as a sheet.
    CHECK(!saving.Call("ui_save_styles", "{}").Ok); // No sheet.
    CHECK(saving.Call("ui_set_styles", R"({"sheet":{"Button":{"Button":"#ff0000"},"*":{"FrameRounding":3}}})").Ok);
    CHECK(saving.Call("ui_save_styles", "{}").Ok);
    ToolResult_t styleSave;
    for (int i = 0; i < 500; ++i)
    {
        styleSave = saving.Call("ui_save_styles", "{}");
        if (styleSave.Text != "Save in progress" && styleSave.Text.find("pending") == std::string::npos)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(styleSave.Ok && styleSave.Text.find("saved") != std::string::npos);
    CHECK(fs::exists(dir / "Styles.json"));
    {
        std::ifstream file(dir / "Styles.json", std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        CHECK(text.find("#ff0000") != std::string::npos && text.find("\n  \"") != std::string::npos);
        CHECK(StyleSheet_t::Parse(text).Ok());
        CHECK(text.find("Button") < text.find("FrameRounding")); // The rules keep their order.
    }
    host.ClearGlobalStyles();

    UiToolsOptions_t badOptions  = saveOptions;
    badOptions.OverrideDirectory = (dir / "missing").u8string();
    ToolRegistry_t badSave;
    CHECK(RegisterUiTools(host, badSave, badOptions));
    CHECK(host.ViewStore().SetView("failure", ViewLayer_e::Disk, R"({"Type":"Window","Title":"Fallback"})").Ok);
    CHECK(badSave.Call("ui_set_view", R"({"id":"failure","document":{"Type":"Window"}})").Ok);
    CHECK(badSave.Call("ui_save_view", R"({"id":"failure"})").Ok);
    ToolResult_t failure;
    for (int i = 0; i < 500; ++i)
    {
        fixture.Queue.RunPending(1000);
        failure = badSave.Call("ui_save_view", R"({"id":"failure"})");
        if (!failure.Ok && failure.Text != "Save in progress")
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(!failure.Ok && failure.Text != "Save in progress");
    CHECK(host.ViewStore().GetViewSource("failure", ViewLayer_e::Runtime));
    CHECK(badSave.Call("ui_remove_view", R"({"id":"failure"})").Ok);
    auto fallback = host.ViewStore().GetViewSource("failure");
    CHECK(fallback && fallback->Layer == ViewLayer_e::Disk && fallback->Text.find("Fallback") != std::string::npos);
    fs::remove_all(dir);
    return g_Failures ? 1 : 0;
}
