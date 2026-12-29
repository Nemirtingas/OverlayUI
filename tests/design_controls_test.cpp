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

#include <memory>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{
struct Fixture : QueueFixture_t
{
    ImGuiTestContext_t Context;
    ControlRegistry_t Controls;
    ConverterRegistry_t Converters;
    ViewModelRegistry_t Models;
    std::shared_ptr<ViewModel_t> Model = std::make_shared<ViewModel_t>();
    bool Checked                       = false;
    Fixture()
    {
        Model->Property("Checked", &Checked);
        Models.Register("Test", Model);
    }
    std::unique_ptr<View_t> Load(std::string_view document)
    {
        auto loaded = ViewLoader_t(Controls, &Converters).Load("Design", document);
        if (!loaded.Ok())
            PrintErrors(loaded.Errors);
        CHECK(loaded.Ok());
        if (!loaded.Ok())
            throw std::runtime_error("Document refused");
        return std::move(loaded.View);
    }
    void Draw(View_t &view)
    {
        Context.RunFrame([&] { view.Draw(Value_t::FromViewModel(Model.get()), &Models); });
    }
    void Click(View_t &view, const char *name)
    {
        const auto rect = view.FindByName(name)->LastRect();
        auto &io        = ImGui::GetIO();
        io.AddMousePosEvent((rect.Min.x + rect.Max.x) / 2, (rect.Min.y + rect.Max.y) / 2);
        Draw(view);
        io.AddMouseButtonEvent(0, true);
        Draw(view);
        io.AddMouseButtonEvent(0, false);
        Draw(view);
    }
};

void CardContainsItsContentAndToggleWritesTwoWay()
{
    Fixture f;
    auto view = f.Load(
        R"({"Type":"Window","Size":[600,400],"Content":{"Type":"Card","Name":"Card","Header":"Options","Content":{"Type":"Toggle","Name":"Switch","Text":"Option","IsChecked":"{Binding Checked, Mode=TwoWay}"}}})");
    f.Draw(*view);
    f.Draw(*view);
    const auto card = view->FindByName("Card")->LastRect();
    CHECK(card.Contains(view->FindByName("Switch")->LastRect().Min));
    f.Click(*view, "Switch");
    CHECK(f.Checked);
    f.Click(*view, "Switch");
    CHECK(!f.Checked);
    CHECK(f.Errors.empty());
}

void DisabledToggleDoesNotWriteAndLiteralStateSurvivesRebuild()
{
    Fixture f;
    auto disabled =
        f.Load(R"({"Type":"Window","Size":[600,400],"Content":{"Type":"Toggle","Name":"Switch","Text":"Disabled","Enabled":false,"IsChecked":"{Binding Checked, Mode=TwoWay}"}})");
    f.Draw(*disabled);
    f.Draw(*disabled);
    f.Click(*disabled, "Switch");
    CHECK(!f.Checked);
    disabled.reset();
    auto first = f.Load(R"({"Type":"Window","Size":[600,400],"Content":{"Type":"Toggle","Name":"Switch","Text":"Option"}})");
    f.Draw(*first);
    f.Draw(*first);
    f.Click(*first, "Switch");
    ControlState_t state;
    first->FindByName("Switch")->SaveState(state);
    CHECK(state.Find("IsChecked") && state.Find("IsChecked")->AsBool());
    auto second = f.Load(R"({"Type":"Window","Size":[600,400],"Content":{"Type":"Toggle","Name":"Switch","Text":"Renamed"}})");
    second->FindByName("Switch")->RestoreState(state);
    ControlState_t restored;
    second->FindByName("Switch")->SaveState(restored);
    CHECK(restored.Find("IsChecked") && restored.Find("IsChecked")->AsBool());
}

void AvatarFallbackAndSearchBoxWorkAcrossDisplaySizes()
{
    Fixture f;
    auto view = f.Load(
        R"({"Type":"Window","Size":[500,300],"Content":{"Type":"StackPanel","Children":[{"Type":"Avatar","Name":"Avatar","Text":"Player","Size":48,"Online":true},{"Type":"SearchBox","Name":"Search","Hint":"Search","Text":"query"}]}})");
    for (const auto &size : {ImVec2(1280, 720), ImVec2(1920, 1080), ImVec2(2560, 1440), ImVec2(3840, 2160)})
    {
        f.Context.SetDisplaySize(size.x, size.y);
        f.Draw(*view);
        f.Draw(*view);
        CHECK(view->FindByName("Avatar")->LastRect().Width() == 48);
        CHECK(view->FindByName("Search")->LastRect().Width() > 0);
        CHECK(ImGui::GetStyle().Alpha == 1.0f);
    }
    CHECK(f.Errors.empty());
}

void ConstrainedWindowStaysVisibleAfterDisplayShrinks()
{
    Fixture f;
    auto view = f.Load(R"({"Type":"Window","Position":[900,600],"Size":[1200,800],"ConstrainToViewport":true,"Content":{"Type":"Text","Text":"Visible"}})");
    f.Context.SetDisplaySize(1920, 1080);
    f.Draw(*view);
    f.Draw(*view);
    f.Context.SetDisplaySize(655, 508);
    f.Draw(*view);
    f.Draw(*view);
    auto rect = view->Root().LastRect();
    CHECK(rect.Min.x >= 0 && rect.Min.y >= 0);
    CHECK(rect.Max.x <= 655 && rect.Max.y <= 508);
}

float SeenAlpha = -1;
class AlphaProbe : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<AlphaProbe> &) {}
    void OnDraw(const DrawContext_t &) override
    {
        SeenAlpha = ImGui::GetStyle().Alpha;
        ImGui::Dummy(ImVec2(10, 10));
    }
};
void TransitionFadesOnAppearanceAndBalancesOpacity()
{
    Fixture f;
    CHECK(f.Controls.Register<AlphaProbe>("AlphaProbe"));
    auto view = f.Load(R"({"Type":"Window","Size":[500,300],"Content":{"Type":"Transition","Duration":0.02,"Content":{"Type":"AlphaProbe"}}})");
    f.Draw(*view);
    CHECK(SeenAlpha == 0);
    for (int i = 0; i < 5; ++i)
        f.Draw(*view);
    CHECK(SeenAlpha == 1);
    CHECK(ImGui::GetStyle().Alpha == 1);
    CHECK(f.Errors.empty());
}

void ResponsiveLayoutIgnoresOldSavedPixels()
{
    Fixture f;
    auto view = f.Load(R"({"Type":"Window","Name":"Responsive","RememberPlacement":false,"Position":[10,20],"Size":[500,300],"Content":{"Type":"Text","Text":"Content"}})");
    ControlState_t old;
    old.Set("WindowX", Value_t(500));
    old.Set("WindowY", Value_t(500));
    old.Set("WindowWidth", Value_t(1200));
    old.Set("WindowHeight", Value_t(900));
    view->Root().RestoreState(old);
    f.Draw(*view);
    f.Draw(*view);
    CHECK(view->Root().LastRect().Width() == 500);
    CHECK(view->Root().LastRect().Min.x == 10);
    ControlState_t saved;
    view->Root().SaveState(saved);
    CHECK(saved.Find("WindowWidth") == nullptr);
}

const TestCase_t g_Tests[] = {
    TEST_CASE(ResponsiveLayoutIgnoresOldSavedPixels),
    TEST_CASE(TransitionFadesOnAppearanceAndBalancesOpacity),
    TEST_CASE(ConstrainedWindowStaysVisibleAfterDisplayShrinks),
    TEST_CASE(CardContainsItsContentAndToggleWritesTwoWay),
    TEST_CASE(DisabledToggleDoesNotWriteAndLiteralStateSurvivesRebuild),
    TEST_CASE(AvatarFallbackAndSearchBoxWorkAcrossDisplaySizes),
};
} // namespace
int main()
{
    return RunTests("design_controls_test", g_Tests);
}
