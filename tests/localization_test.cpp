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

#include <OverlayUi/Binding.h>
#include <OverlayUi/Localization.h>
#include <OverlayUi/UiHost.h>

#include <string>
#include <vector>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

const char *const kReference = R"({
  "$Format": { "Date": "%Y-%m-%d", "Time": "%H:%M" },
  "Inventory": {
    "Title": "Inventory",
    "ItemCount": { "=0": "No item", "=1": "One item", "Other": "{0} items" },
    "Weight": "{0:F1} kg",
    "Slot": { "Weapon": "Weapon", "Armor": "Armor" },
    "Volume": "Volume %.2f",
    "Moved": "{0} moved to {1}"
  },
  "Plain": "Plain text"
})";

Language_t ParseOk(const char *json)
{
    LanguageParseResult_t result = Language_t::Parse(json);
    CHECK(result.Ok);
    return std::move(result.Language);
}

size_t CountContaining(const std::vector<std::string> &lines, const std::string &text)
{
    size_t count = 0;
    for (const std::string &line : lines)
        count += line.find(text) != std::string::npos ? 1 : 0;
    return count;
}

void ParseFlattensSectionsAndVariants()
{
    const LanguageParseResult_t result = Language_t::Parse(kReference);
    CHECK(result.Ok);
    CHECK(result.Warnings.empty());
    CHECK((result.Language.Keys() == std::vector<std::string>{"Inventory.ItemCount", "Inventory.Moved", "Inventory.Slot.Armor", "Inventory.Slot.Weapon",
                                                               "Inventory.Title", "Inventory.Volume", "Inventory.Weight", "Plain"}));

    const LanguageText_t *count = result.Language.Find("Inventory.ItemCount");
    CHECK(count != nullptr && count->Text == "{0} items" && count->Exact.size() == 2 && count->Exact[1].first == 1 && count->Exact[1].second == "One item");
    CHECK(result.Language.Find("Inventory") == nullptr);
    CHECK(result.Language.Format().Date == "%Y-%m-%d" && result.Language.Format().DecimalSeparator.empty());
}

void ParseSkipsWhatItCannotUse()
{
    const LanguageParseResult_t result = Language_t::Parse(R"({
      "$Format": { "Date": "%d %B", "Weekday": "%A", "DecimalSeparator": "12" },
      "$Comment": "nothing",
      "Number": 12,
      "1Bad": "starts with a digit",
      "Broken": "a lone } brace",
      "Good": "kept",
      "Section": { "Other": "not variants", "Name": "a section with an Other member" }
    })");
    CHECK(result.Ok);
    CHECK(result.Warnings.size() == 7);
    CHECK(CountContaining(result.Warnings, "/$Format/Date: unknown sequence %B") == 1);
    CHECK(CountContaining(result.Warnings, "/$Format/Weekday: unknown setting") == 1);
    CHECK(CountContaining(result.Warnings, "/$Format/DecimalSeparator") == 1);
    CHECK(CountContaining(result.Warnings, "/$Comment") == 1);
    CHECK(CountContaining(result.Warnings, "/Number") == 1);
    CHECK(CountContaining(result.Warnings, "/1Bad") == 1);
    CHECK(CountContaining(result.Warnings, "/Broken: a lone '}'") == 1);
    CHECK((result.Language.Keys() == std::vector<std::string>{"Good", "Section.Name", "Section.Other"}));
    CHECK(result.Language.Format().Date.empty());

    CHECK(!Language_t::Parse("[1, 2]").Ok);
    CHECK(!Language_t::Parse("{ not json").Ok);
}

void ReferenceAndSelectedLanguage()
{
    QueueFixture_t fixture;
    Localization_t localization;
    CHECK(localization.SetReference(ParseOk(kReference)).empty());
    CHECK(localization.Tr("Inventory.Title") == "Inventory");

    const uint64_t revision = localization.Revision();
    const std::vector<std::string> reports = localization.SetLanguage(ParseOk(R"({ "Inventory": { "Title": "Inventaire" } })"));
    CHECK(reports.empty());
    CHECK(localization.Revision() != revision);
    CHECK(localization.Tr("Inventory.Title") == "Inventaire");
    CHECK(localization.Tr("Plain") == "Plain text"); // not translated: the reference

    // A key no language has: the key itself, reported once.
    CHECK(localization.Tr("Nowhere.Key") == "Nowhere.Key");
    CHECK(localization.Tr("Nowhere.Key") == "Nowhere.Key");
    CHECK(fixture.Count("Nowhere.Key") == 1);

    // Missing keys are reported up to a limit, with a last word, then no more: endless distinct keys grow neither the memory nor the log.
    for (int i = 0; i < 1000; ++i)
        CHECK(localization.Tr("Nowhere.Key" + std::to_string(i)) == "Nowhere.Key" + std::to_string(i));
    CHECK(fixture.Count("no language has the text") == 256);
    CHECK(fixture.Count("the next missing keys are not reported") == 1);
    CHECK(!localization.Has("Nowhere.Key") && localization.Has("Plain"));

    localization.ClearLanguage();
    CHECK(localization.Tr("Inventory.Title") == "Inventory");
}

void TranslationsAreCheckedAgainstTheReference()
{
    QueueFixture_t fixture;
    Localization_t localization;
    localization.SetReference(ParseOk(kReference));

    const std::vector<std::string> reports = localization.SetLanguage(ParseOk(R"({
      "Inventory": {
        "Title": "Inventaire",
        "Weight": "{1} kg",
        "Volume": "Volume %s",
        "Moved": "{1} reçoit {0}",
        "ItemCount": { "=1": "Un objet", "Other": "{0} objets" }
      },
      "Unknown": "pas une clé"
    })"));
    CHECK(reports.size() == 3);
    CHECK(CountContaining(reports, "Unknown: not a key of the reference") == 1);
    CHECK(CountContaining(reports, "Inventory.Weight: uses a parameter") == 1);
    CHECK(CountContaining(reports, "Inventory.Volume: must contain the conversions %.2f") == 1);

    CHECK(localization.Tr("Inventory.Title") == "Inventaire");
    CHECK(localization.Tr("Inventory.Weight", {Value_t(2.5)}) == "2.5 kg"); // refused: the reference
    CHECK(localization.Tr("Inventory.Volume") == "Volume %.2f");
    CHECK(localization.Tr("Inventory.Moved", {Value_t("sword"), Value_t("Alice")}) == "Alice reçoit sword"); // reordered
    CHECK(localization.TrPlural("Inventory.ItemCount", 1, {Value_t(int64_t(1))}) == "Un objet");
    CHECK(localization.TrPlural("Inventory.ItemCount", 0, {Value_t(int64_t(0))}) == "0 objets"); // no "=0" variant: Other
}

void ParametersVariantsAndNumbers()
{
    QueueFixture_t fixture;
    Localization_t localization;
    localization.SetReference(ParseOk(kReference));

    CHECK(localization.TrPlural("Inventory.ItemCount", 0) == "No item");
    CHECK(localization.TrPlural("Inventory.ItemCount", 1, {Value_t(1.0)}) == "One item");
    CHECK(localization.TrPlural("Inventory.ItemCount", 7, {Value_t(int64_t(7))}) == "7 items");
    CHECK(localization.Tr("Inventory.ItemCount", {Value_t(int64_t(1))}) == "1 items"); // no plural value: Other, never the first parameter
    CHECK(localization.Tr("Inventory.ItemCount") == " items");                          // nothing in the place of {0}
    const Value_t half(1.5);
    CHECK(localization.Translate("Inventory.ItemCount", &half, 1, &half) == "1.5 items"); // not an integer: Other
    CHECK(localization.Tr("Inventory.Weight", {Value_t(int64_t(3))}) == "3.0 kg");
    CHECK(localization.Tr("Inventory.Weight", {Value_t("heavy")}) == " kg");

    localization.SetLanguage(ParseOk(R"({ "$Format": { "DecimalSeparator": "," }, "Inventory": { "Weight": "{0:F1} kg" } })"));
    CHECK(localization.Tr("Inventory.Weight", {Value_t(2.26)}) == "2,3 kg");
    CHECK(localization.Tr("Inventory.ItemCount", {Value_t(1.5)}) == "1,5 items");
    CHECK(localization.FormatNumber(0.5, 2) == "0,50");
    CHECK(localization.Format().Date == "%Y-%m-%d"); // not given: the reference's
}

void TheConverterChoosesTheKeyFromTheValue()
{
    QueueFixture_t fixture;
    Localization_t localization;
    localization.SetReference(ParseOk(kReference));

    CHECK(localization.Convert(Value_t("Armor"), Value_t("Inventory.Slot.{0}")) == std::optional<std::string>("Armor"));
    CHECK(localization.Convert(Value_t(true), Value_t("Inventory.Slot.{0}")) == std::optional<std::string>("Inventory.Slot.true")); // a name: no text, the key
    CHECK(localization.Convert(Value_t("Plain"), Value_t()) == std::nullopt);                                                       // the parameter is required
    CHECK(localization.Convert(Value_t(int64_t(4)), Value_t("Inventory.ItemCount")) == std::optional<std::string>("4 items"));
    CHECK(localization.Convert(Value_t(int64_t(1)), Value_t("Inventory.ItemCount")) == std::optional<std::string>("1 items")); // no variant
    CHECK(!localization.Convert(Value_t(int64_t(4)), Value_t()).has_value());
    CHECK(!localization.Convert(Value_t("x"), Value_t(int64_t(1))).has_value());

    // The value cannot leave the prefix of the view: it must be one name.
    for (const char *value : {"Inventory.Title", ".Weapon", "Weapon.", "", "two words", "{0}", "1st"})
        CHECK(!localization.Convert(Value_t(value), Value_t("Inventory.Slot.{0}")).has_value());
    CHECK(fixture.Count("Inventory.Title") == 0);
}

void DatesAndTimes()
{
    std::tm time{};
    time.tm_year = 2026 - 1900;
    time.tm_mon  = 10;
    time.tm_mday = 8;
    time.tm_hour = 0;
    time.tm_min  = 5;
    time.tm_sec  = 9;

    CHECK(FormatDateTime("%d/%m/%Y", time) == "08/11/2026");
    CHECK(FormatDateTime("%e.%m.%y", time) == "8.11.26");
    CHECK(FormatDateTime("%I:%M:%S %p", time) == "12:05:09 AM");
    CHECK(FormatDateTime("%Hh%M 100%%", time) == "00h05 100%");
    CHECK(CheckDateTimePattern("%d/%m/%Y").empty());
    CHECK(!CheckDateTimePattern("%c").empty());
    CHECK(!CheckDateTimePattern("50%").empty());

    QueueFixture_t fixture;
    Localization_t localization;
    localization.SetReference(ParseOk(R"({ "$Format": { "Date": "%m/%d/%Y" } })"));
    CHECK(localization.FormatDate(time) == "11/08/2026");
    CHECK(localization.FormatTime(time) == "00:05"); // the default
}

struct Model_t : ViewModel_t
{
    Model_t()
    {
        Property("Count", &Count);
        Property("Item", &Item);
        Property("Target", &Target);
        Property("Slot", &Slot);
    }
    int Count          = 1;
    std::string Item   = "sword";
    std::string Target = "Alice";
    std::string Slot   = "Weapon";
};

void TheShortFormShowsTheTextOfTheHost()
{
    QueueFixture_t fixture;
    UiHost_t host(fixture.Queue);
    host.Localization().SetReference(ParseOk(kReference));

    BoundResult_t<std::string> title = Bound_t<std::string>::FromString("{Tr Inventory.Title}", &host.Converters());
    CHECK(title.Ok);
    const BindingContext_t context;
    CHECK(title.Bound.Get(context) == "Inventory");

    host.Localization().SetLanguage(ParseOk(R"({ "Inventory": { "Title": "Inventaire", "Moved": "{1} reçoit {0}" } })"));
    CHECK(title.Bound.Get(context) == "Inventaire"); // the next read sees the new language

    Model_t model;
    const BindingContext_t modelContext(Value_t::FromViewModel(&model));
    const ConverterRegistry_t &converters = host.Converters();

    BoundResult_t<std::string> moved   = Bound_t<std::string>::FromString("{Tr Inventory.Moved, Item, Target}", &converters);
    BoundResult_t<std::string> plural  = Bound_t<std::string>::FromString("{Tr Inventory.ItemCount, Count, Plurals=Count}", &converters);
    BoundResult_t<std::string> other   = Bound_t<std::string>::FromString("{Tr Inventory.ItemCount, Count}", &converters);
    BoundResult_t<std::string> slot    = Bound_t<std::string>::FromString("{Binding Slot, Converter=Tr, ConverterParameter='Inventory.Slot.{0}'}", &converters);
    CHECK(moved.Ok && plural.Ok && other.Ok && slot.Ok);
    CHECK(moved.Bound.Get(modelContext) == "Alice reçoit sword");
    CHECK(plural.Bound.Get(modelContext) == "One item");
    CHECK(other.Bound.Get(modelContext) == "1 items"); // without Plurals: Other
    CHECK(slot.Bound.Get(modelContext) == "Weapon");

    model.Count  = 0;
    model.Target = "Bob";
    model.Slot   = "Armor";
    CHECK(moved.Bound.Get(modelContext) == "Bob reçoit sword");
    CHECK(plural.Bound.Get(modelContext) == "No item");
    CHECK(slot.Bound.Get(modelContext) == "Armor");

    // No data context: the parameters are empty, not errors.
    CHECK(moved.Bound.Get(context) == " reçoit ");
    CHECK(fixture.Errors.empty());

    // A path that fails: reported once, the fallback (empty).
    BoundResult_t<std::string> wrong = Bound_t<std::string>::FromString("{Tr Inventory.Moved, Item, Nope}", &converters);
    CHECK(wrong.Ok);
    CHECK(wrong.Bound.Get(modelContext).empty());
    CHECK(wrong.Bound.Get(modelContext).empty());
    CHECK(fixture.Count("cannot read the parameter {1}") == 1);
}

void TheShortFormIsChecked()
{
    const BindingTextResult_t parsed = ParseBindingString("{Tr Inventory.Moved, Item.Name, Items[2], Plurals=Count}");
    CHECK(parsed.IsBinding());
    CHECK(parsed.Spec.Source == BindingSource_e::Text && parsed.Spec.Text == "Inventory.Moved" && parsed.Spec.Converter.empty());
    CHECK(parsed.Spec.Parameters.size() == 2 && parsed.Spec.Parameters[1].Text() == "Items[2]");
    CHECK(parsed.Spec.Plurals && parsed.Spec.Plurals->Text() == "Count");
    CHECK(ParseBindingString("{ Tr  Plain }").IsBinding());
    CHECK(ParseBindingString("{Tr Plain,Count,Plurals = Count}").IsBinding());

    CHECK(!ParseBindingString("{Tr}").Ok());
    CHECK(!ParseBindingString("{Tr }").Ok());
    CHECK(!ParseBindingString("{Tr A B}").Ok());
    CHECK(!ParseBindingString("{Tr 1A}").Ok());
    CHECK(!ParseBindingString("{Tr A..B}").Ok());
    CHECK(!ParseBindingString("{Tr A, Mode=TwoWay}").Ok());
    CHECK(!ParseBindingString("{Tr A, Plurals=X, Plurals=Y}").Ok());
    CHECK(!ParseBindingString("{Tr A, }").Ok());
    CHECK(!ParseBindingString("{Tr A, Plurals=}").Ok());
    CHECK(!ParseBindingString("{Tr A, B C}").Ok());
    CHECK(!ParseBindingString("{Tr A, 0,1,2,3,4,5,6,7,8,9,10}").Ok());
    CHECK(!ParseBindingString("{Tr A, X Y}").Ok());
    CHECK(!ParseBindingString("{Tr A}x").Ok());
    CHECK(!ParseBindingString("{TrA}").Ok());
    CHECK(ParseBindingString("{{Tr A}").Literal == "{Tr A}");

    QueueFixture_t fixture;
    ConverterRegistry_t converters;
    CHECK(!Bound_t<std::string>::FromString("{Tr A}", &converters).Ok); // a registry without localization

    UiHost_t host(fixture.Queue);
    for (const char *text : {"{Tr Inventory.Title}", "{Tr Inventory.Moved, Item, Target, Plurals=Count}"})
    {
        const BoundResult_t<std::string> bound = Bound_t<std::string>::FromString(text, &host.Converters());
        CHECK(bound.Ok && bound.Bound.Binding() != nullptr && bound.Bound.Binding()->Describe() == text);
        CHECK(ParseBindingString(bound.Bound.Binding()->Describe()).Spec == bound.Bound.Binding()->Spec());
    }
}

const TestCase_t g_Tests[] = {
    TEST_CASE(ParseFlattensSectionsAndVariants),
    TEST_CASE(ParseSkipsWhatItCannotUse),
    TEST_CASE(ReferenceAndSelectedLanguage),
    TEST_CASE(TranslationsAreCheckedAgainstTheReference),
    TEST_CASE(ParametersVariantsAndNumbers),
    TEST_CASE(TheConverterChoosesTheKeyFromTheValue),
    TEST_CASE(DatesAndTimes),
    TEST_CASE(TheShortFormShowsTheTextOfTheHost),
    TEST_CASE(TheShortFormIsChecked),
};

} // namespace

int main()
{
    return RunTests("localization_test", g_Tests);
}
