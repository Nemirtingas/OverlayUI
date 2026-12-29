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

// Styles changed while the application runs: a theme switched by code (the global sheet), a theme file of a watched folder (Styles.json), the Styles
// of a view and the inline Style of its controls replaced with the view, a class changed by a reload, and a font that a sheet may only name once it is
// registered. What the controls see is read inside their draw by a probe control.

#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include <OverlayUi/DiskViewSource.h>
#include <OverlayUi/Style.h>
#include <OverlayUi/UiHost.h>

#include OVERLAYUI_IMGUI_INTERNAL_HEADER

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>

using namespace OverlayUi;
using namespace OverlayUi::Tests;
using namespace std::chrono_literals;

namespace
{

bool Near(const ImVec4 &a, const ImVec4 &b)
{
    return std::fabs(a.x - b.x) < 0.002f && std::fabs(a.y - b.y) < 0.002f && std::fabs(a.z - b.z) < 0.002f && std::fabs(a.w - b.w) < 0.002f;
}

constexpr ImVec4 kRed   = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);
constexpr ImVec4 kGreen = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
constexpr ImVec4 kBlue  = ImVec4(0.0f, 0.0f, 1.0f, 1.0f);
constexpr ImVec4 kWhite = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);

// What a probe saw of the ImGui style while it was drawn.
struct Seen_t
{
    ImVec4 Text         = ImVec4(0, 0, 0, 0);
    ImVec4 Button       = ImVec4(0, 0, 0, 0);
    ImVec2 FramePadding = ImVec2(0, 0);
    float Alpha         = 0.0f;
    ImFont *Font        = nullptr;
    int Draws           = 0;
};

std::map<std::string, Seen_t> g_Seen;

class ColorProbe_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<ColorProbe_t> &type) { type.Property("Tag", &ColorProbe_t::_Tag); }

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        ImGui::TextUnformatted("probe");
        Seen_t &seen      = g_Seen[_Tag];
        seen.Text         = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        seen.Button       = ImGui::GetStyleColorVec4(ImGuiCol_Button);
        seen.FramePadding = ImGui::GetStyle().FramePadding;
        seen.Alpha        = ImGui::GetStyle().Alpha;
        seen.Font         = ImGui::GetFont();
        ++seen.Draws;
    }

  private:
    std::string _Tag;
};

struct StyleFixture_t : QueueFixture_t
{
    StyleFixture_t()
    {
        g_Seen.clear();
        Host = std::make_unique<UiHost_t>(Queue);
        CHECK(Host->Controls().Register<ColorProbe_t>("ColorProbe"));
    }

    // Draws a frame and returns what the probe `tag` saw in it (Draws counts the frames it was drawn in).
    Seen_t Draw(const std::string &tag = "a")
    {
        Context.RunFrame([&] { Host->Frame(); });
        return g_Seen[tag];
    }

    void Add(const std::string &id, const std::string &json)
    {
        const AddViewResult_t result = Host->AddView(id, json);
        if (!result.Ok())
            std::fprintf(stderr, "    AddView(%s): %s\n", id.c_str(), result.ErrorText().c_str());
        CHECK(result.Ok());
    }

    ImGuiTestContext_t Context;
    std::unique_ptr<UiHost_t> Host; // Last: destroyed first, in the queue.
};

// A window holding probes. `children` are the probes, `extra` members of the root object ("Styles"...).
std::string ProbeWindow(const std::string &children, const std::string &extra = {})
{
    std::string json = R"({"Type":"Window","Name":"W","Title":"Styled","ShowWhen":"Always","Content":{"Type":"StackPanel","Children":[)" + children + "]}";
    if (!extra.empty())
        json += "," + extra;
    return json + "}";
}

const char *kDarkTheme  = R"({"*":{"Text":"#ffffff","FramePadding":[4,2]},"Button":{"Button":"#0000ff"},".accent":{"Text":"#ff0000"}})";
const char *kLightTheme = R"({"*":{"Text":"#00ff00","FramePadding":[10,6]},".accent":{"Text":"#0000ff","Opacity":0.5}})";

// ----- Tests ----------------------------------------------------------------------------------------------------------------------------------

void ThemeSwitchedByCodeReachesTheNextFrame()
{
    StyleFixture_t f;
    f.Add("Main", ProbeWindow(R"({"Type":"ColorProbe","Tag":"a"},{"Type":"ColorProbe","Tag":"b","Class":"accent"})"));
    const Seen_t defaults = f.Draw();

    CHECK(f.Host->SetGlobalStyles(kDarkTheme).Ok());
    Seen_t a = f.Draw();
    CHECK(Near(a.Text, kWhite) && a.FramePadding.x == 4.0f && a.FramePadding.y == 2.0f);
    CHECK(Near(g_Seen["b"].Text, kRed));

    // The views are not reloaded: the same controls draw with the new sheet from the next frame.
    const View_t *view = f.Host->FindView("Main");
    CHECK(f.Host->SetGlobalStyles(kLightTheme).Ok());
    a = f.Draw();
    CHECK(f.Host->FindView("Main") == view);
    CHECK(Near(a.Text, kGreen) && a.FramePadding.x == 10.0f);
    CHECK(Near(g_Seen["b"].Text, kBlue) && std::fabs(g_Seen["b"].Alpha - defaults.Alpha * 0.5f) < 0.002f);

    // A refused theme keeps the current one; clearing it gives the ImGui style back.
    const StyleSheetResult_t refused = f.Host->SetGlobalStyles(R"({"*":{"Text":"not a color"}})");
    CHECK(!refused.Ok() && HasError(refused.Errors, LoadErrorKind_e::InvalidValue, "/*/Text"));
    if (!HasError(refused.Errors, LoadErrorKind_e::InvalidValue, "/*/Text"))
        PrintErrors(refused.Errors);
    CHECK(Near(f.Draw().Text, kGreen));
    f.Host->ClearGlobalStyles();
    a = f.Draw();
    CHECK(Near(a.Text, defaults.Text) && a.FramePadding.x == defaults.FramePadding.x);
    CHECK(f.Errors.empty());
}

void ViewStylesAndInlineStylesAreReloadedWithTheView()
{
    StyleFixture_t f;
    CHECK(f.Host->SetGlobalStyles(kDarkTheme).Ok());
    f.Add("Main", ProbeWindow(R"({"Type":"ColorProbe","Tag":"a"},{"Type":"ColorProbe","Tag":"b"})"));
    CHECK(Near(f.Draw().Text, kWhite));

    // The Styles of the view override the global sheet; the inline Style of a control overrides both.
    ViewStore_t &store = f.Host->ViewStore();
    const std::string styled =
        ProbeWindow(R"({"Type":"ColorProbe","Tag":"a"},{"Type":"ColorProbe","Tag":"b","Style":{"Text":"#0000ff"}})", R"("Styles":{"ColorProbe":{"Text":"#00ff00"}})");
    CHECK(store.SetView("Main", ViewLayer_e::Runtime, styled).Ok);
    CHECK(Near(f.Draw().Text, kGreen));
    CHECK(Near(g_Seen["b"].Text, kBlue));
    CHECK(g_Seen["a"].FramePadding.x == 4.0f && g_Seen["a"].FramePadding.y == 2.0f); // Not declared by the view: still the global sheet's.

    // A view whose Styles are refused is not loaded: the displayed one keeps its styles.
    const SetViewResult_t refused = store.SetView("Main", ViewLayer_e::Runtime, ProbeWindow(R"({"Type":"ColorProbe","Tag":"a"})", R"("Styles":{"ColorProbe":{"NoSuchStyle":1}})"));
    CHECK(!refused.Ok && HasError(refused.Errors, LoadErrorKind_e::UnknownProperty, "/Styles/ColorProbe/NoSuchStyle"));
    if (!HasError(refused.Errors, LoadErrorKind_e::UnknownProperty, "/Styles/ColorProbe/NoSuchStyle"))
        PrintErrors(refused.Errors);
    CHECK(Near(f.Draw().Text, kGreen));

    // Back to the embedded document: back to the global sheet.
    CHECK(store.ClearView("Main", ViewLayer_e::Runtime));
    CHECK(Near(f.Draw().Text, kWhite));
    CHECK(Near(g_Seen["b"].Text, kWhite));
    CHECK(f.Errors.empty());
}

void ClassChangedByAReload()
{
    StyleFixture_t f;
    CHECK(f.Host->SetGlobalStyles(kDarkTheme).Ok());
    f.Add("Main", ProbeWindow(R"({"Type":"ColorProbe","Tag":"a"})"));
    CHECK(Near(f.Draw().Text, kWhite));
    CHECK(f.Host->ViewStore().SetView("Main", ViewLayer_e::Runtime, ProbeWindow(R"({"Type":"ColorProbe","Tag":"a","Class":"big accent"})")).Ok);
    CHECK(Near(f.Draw().Text, kRed));
    CHECK(f.Errors.empty());
}

void FontsAreNamedOnceRegistered()
{
    StyleFixture_t f;
    ImFont *defaultFont = ImGui::GetIO().Fonts->AddFontDefault();
    ImFont *titleFont   = ImGui::GetIO().Fonts->AddFontDefault();
    f.Add("Main", ProbeWindow(R"({"Type":"ColorProbe","Tag":"a"})"));
    f.Draw();

    // A sheet that names an unknown font is refused, with the pointer of the declaration.
    const char *sheet                = R"({"ColorProbe":{"Font":"Title"}})";
    const StyleSheetResult_t unknown = f.Host->SetGlobalStyles(sheet);
    CHECK(!unknown.Ok() && HasError(unknown.Errors, LoadErrorKind_e::InvalidValue, "/ColorProbe/Font"));
    if (!HasError(unknown.Errors, LoadErrorKind_e::InvalidValue, "/ColorProbe/Font"))
        PrintErrors(unknown.Errors);

    // Registered by the application, the font can be named, and replacing it reaches the controls at their next frame.
    CHECK(f.Host->Fonts().Set("Title", titleFont));
    CHECK(f.Host->SetGlobalStyles(sheet).Ok());
    CHECK(f.Draw().Font == titleFont);
    CHECK(f.Host->Fonts().Set("Title", defaultFont));
    CHECK(f.Draw().Font == defaultFont);
    CHECK(f.Errors.empty());
}

void ThemeFileOfAWatchedFolderIsHotReloaded()
{
    StyleFixture_t f;
    f.Add("Main", ProbeWindow(R"({"Type":"ColorProbe","Tag":"a"})"));
    const Seen_t defaults = f.Draw();

    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("overlay-ui-runtime-styles-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    auto write = [&](const char *text)
    {
        std::ofstream out(dir / "Styles.json", std::ios::binary | std::ios::trunc);
        out << text;
    };

    f.Frame.Release();
    // Pumps the queue like the frames of an application, and draws a frame each time; true once the probe sees `expected`.
    auto drawUntil = [&](const ImVec4 &expected, std::chrono::milliseconds timeout)
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline)
        {
            f.Queue.RunPending(1000);
            {
                FrameScope_t frame = f.Queue.EnterFrame();
                if (Near(f.Draw().Text, expected))
                    return true;
            }
            std::this_thread::sleep_for(10ms);
        }
        return false;
    };

    {
        DiskViewSource_t source(*f.Host, f.Queue, dir);
        write(kDarkTheme);
        CHECK(drawUntil(kWhite, 5s));
        write(kLightTheme);
        CHECK(drawUntil(kGreen, 5s));

        // A theme saved with a mistake: the last good one stays.
        write(R"({"*":{"Text":"#00ff0"}})");
        CHECK(!drawUntil(defaults.Text, 1500ms));
        CHECK(drawUntil(kGreen, 100ms));

        // The file removed: no global sheet any more.
        std::filesystem::remove(dir / "Styles.json");
        CHECK(drawUntil(defaults.Text, 5s));
        source.Stop();
    }
    std::filesystem::remove_all(dir);
    f.Frame = f.Queue.EnterFrame();
}

} // namespace

int main()
{
    const TestCase_t tests[] = {
        TEST_CASE(ThemeSwitchedByCodeReachesTheNextFrame),
        TEST_CASE(ViewStylesAndInlineStylesAreReloadedWithTheView),
        TEST_CASE(ClassChangedByAReload),
        TEST_CASE(FontsAreNamedOnceRegistered),
        TEST_CASE(ThemeFileOfAWatchedFolderIsHotReloaded),
    };
    return RunTests("runtime_styles_test", tests);
}
