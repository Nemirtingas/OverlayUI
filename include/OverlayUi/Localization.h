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

#pragma once

#include <OverlayUi/Value.h>

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Localization
// ------------
// The texts of the views come from a language: a JSON document that gives a text to each key. A view names a key instead of writing the text:
//
//     "Text": "{Tr Inventory.Title}"                                         a text without parameter
//     "Text": "{Tr Inventory.Moved, Item.Name, Target}"                      `{0}` is Item.Name, `{1}` is Target (paths from the data context)
//     "Text": "{Tr Inventory.ItemCount, Count, Plurals=Count}"               Count chooses the variant (below) and is `{0}`
//     "Text": "{Binding Slot, Converter=Tr, ConverterParameter='Inventory.Slot.{0}'}"   the bound value chooses the key
//
// The short form is described in Binding.h. Its parameters are read like bindings, on every frame: a path that reaches nothing (a null value) leaves
// its place empty; a path that fails is reported once.
//
// The host keeps two languages (Localization_t, owned by UiHost_t): the reference, which holds every key (the language the application ships with),
// and the selected one, which may translate only part of them. A key the selected language does not translate shows the text of the reference; a key
// the reference does not know shows the key itself, and is reported once (ReportUiError). Changing the selected language reaches every view at its next
// frame: the bindings read the texts again on every frame (a OneTime binding keeps the text it read first).
//
// The document of a language
// --------------------------
//     {
//       "$Format": { "Date": "%d/%m/%Y", "Time": "%H:%M", "DecimalSeparator": "," },
//       "Inventory": {
//         "Title": "Inventory",
//         "ItemCount": { "=0": "No item", "=1": "One item", "Other": "{0} items" },
//         "Slot": { "Weapon": "Weapon", "Armor": "Armor" }
//       }
//     }
//
//  - A member whose value is a string is a text. Its key is the path of the member, the names joined by dots: `Inventory.Title`. A name is an
//    identifier (letters, digits, '_', not starting with a digit), so a key is a valid binding path too.
//  - A member whose value is an object is a section, unless it is a set of variants (below). Sections may be nested.
//  - Variants (plurals): an object that has an "Other" member and whose other members are named "=<integer>" ("=0", "=1", "=-1"), all strings. The text
//    is chosen by the value that the view names with `Plurals=` (the code: TrPlural): the variant "=<value>" when there is one, "Other" otherwise (also
//    when the value is not an integer). Without that value, "Other". Languages whose plural rules need more than exact numbers get "Other" for the rest.
//  - "$Format", at the top only: how this language writes values, the only settings there are (a missing one keeps the reference's, then the default):
//      Date              the pattern of a date, default "%Y-%m-%d";
//      Time              the pattern of a time, default "%H:%M";
//      DecimalSeparator  the character between the integer and the decimal part of a number, default ".".
//    A pattern knows %Y (2026), %y (26), %m (01-12), %d (01-31), %e (1-31), %H (00-23), %I (01-12), %M (00-59), %S (00-59), %p (AM/PM) and %%. Any
//    other character is copied. Another `%` sequence makes the setting invalid (reported, ignored).
//  - Any other member is ignored and reported: a name that starts with `$`, a value that is not a string or an object, a name that is not an
//    identifier.
//
// Parameters
// ----------
// A text may contain `{0}` to `{9}`: the parameters, as ToString gives them (a Double with the decimal separator of the language); `{0:F2}` is a number
// with exactly 2 decimals (0 to 9). `{{` and `}}` are literal braces. The view gives one parameter (the bound value); the code of the host gives as many
// as it needs (Localization_t::Tr). A parameter that is missing or of the wrong type shows nothing.
//
// The `Tr` converter (`{Binding X, Converter=Tr, ConverterParameter=Key}`, the parameter is required) gives the bound value as `{0}`, and never
// chooses a variant. Its key may contain `{0}`: the bound value then chooses the key (`ConverterParameter='Inventory.Slot.{0}'` with the value
// "Weapon" reads `Inventory.Slot.Weapon`). This is how an enumeration or a boolean is shown as a text. The value must then be one name (letters,
// digits, '_', not starting with a digit: "Weapon", "true"): it can only choose a key under the prefix the view wrote, never another key of the
// language (a value "Other.Key", "" or "two words" is rejected, and the binding shows its fallback).
//
// A text of the selected language is checked against the text of the reference that has the same key, and replaced by it (reported) when:
//  - it uses a parameter that the reference does not use (`{1}` when the reference has only `{0}`); leaving one out is fine ("One item");
//  - it is malformed (a lone brace, `{0:X}`);
//  - the reference contains printf conversions (`%.2f`, `%d`: the text is the format of a slider, given to ImGui) and the text does not have exactly the
//    same ones, in the same order. A text whose reference has none is not checked: a key that a view uses as a printf format must have a conversion in
//    the reference.
// A key that the reference does not have is ignored and reported. The reports of SetLanguage are returned to the host, which shows them to its user.
//
// Threads
// -------
// Parsing a language (Language_t::Parse) runs anywhere. Localization_t runs in the UI queue only, like the controls that read it.

namespace OverlayUi
{

// How a language writes values. See "$Format" above.
struct LanguageFormat_t
{
    std::string Date             = "%Y-%m-%d";
    std::string Time             = "%H:%M";
    std::string DecimalSeparator = ".";
};

// One key of a language: its text, or its variants.
struct LanguageText_t
{
    std::string Text;                                 // The text, or the "Other" variant.
    std::vector<std::pair<int64_t, std::string>> Exact; // The "=<integer>" variants, in the order of the document. Empty: a simple text.
};

struct LanguageParseResult_t;

// A parsed language document. Immutable; cheap to move.
class Language_t
{
  public:
    // Reads a document. Fails (Ok false, `Error`) only when the text is not JSON or its root is not an object; a member that cannot be used is skipped
    // and described in `Warnings` (its JSON pointer first).
    static LanguageParseResult_t Parse(std::string_view json);

    // The text of `key`, or null.
    const LanguageText_t *Find(std::string_view key) const;

    // The keys, in alphabetical order.
    std::vector<std::string> Keys() const;
    size_t Size() const { return _Texts.size(); }
    bool Empty() const { return _Texts.empty(); }

    // The settings that "$Format" gives; a setting it does not give is empty.
    const LanguageFormat_t &Format() const { return _Format; }

  private:
    friend struct LanguageParser_t;
    friend class Localization_t;

    std::map<std::string, LanguageText_t, std::less<>> _Texts;
    LanguageFormat_t _Format{"", "", ""};
};

struct LanguageParseResult_t
{
    bool Ok = false;
    Language_t Language;
    std::string Error;                 // Ok false: why the document was refused.
    std::vector<std::string> Warnings; // "<JSON pointer>: <message>" for each member that was skipped.
};

// The languages of a host: the reference and the selected one. UI queue only (asserted in Debug).
class Localization_t
{
  public:
    Localization_t();

    // The language that has every key. Replaces the previous reference; the selected language is checked again against it (its reports are returned).
    std::vector<std::string> SetReference(Language_t reference);

    // Selects a language. Its texts are checked against the reference; each text refused, and each key the reference does not have, is described in
    // the result ("<key>: <message>") and not used.
    std::vector<std::string> SetLanguage(Language_t language);

    // Back to the reference alone.
    void ClearLanguage();

    // Changes each time the texts change (SetReference, SetLanguage, ClearLanguage).
    uint64_t Revision() const { return _Revision; }

    // The text of `key` without parameter (a text that names one shows nothing in its place). The key itself when no language has it (reported once
    // per key).
    std::string Tr(std::string_view key) const;

    // The text of `key` with its parameters `{0}`, `{1}`... ("Other" for a key with variants).
    std::string Tr(std::string_view key, const std::vector<Value_t> &parameters) const;

    // The same, with the variant that `plural` chooses.
    std::string TrPlural(std::string_view key, int64_t plural, const std::vector<Value_t> &parameters = {}) const;

    // What `{Tr Key, ...}` reads: `count` parameters, and the value that chooses the variant (null: "Other").
    std::string Translate(std::string_view key, const Value_t *parameters, size_t count, const Value_t *plural) const;

    // True when the reference or the selected language has `key`.
    bool Has(std::string_view key) const;

    // What the Tr converter does: `parameter` is the key (its `{0}` replaced by the value, which must then be one name) and `value` the parameter of
    // the text. Empty when the parameter is not a string, or the value cannot be put in the key.
    std::optional<std::string> Convert(const Value_t &value, const Value_t &parameter) const;

    // How values are written: the settings of the selected language, then those of the reference, then the defaults.
    const LanguageFormat_t &Format() const { return _Format; }

    // A date or a time, with the patterns of Format(). The fields of `time` that the pattern does not name are not read.
    std::string FormatDate(const std::tm &time) const;
    std::string FormatTime(const std::tm &time) const;

    // A number with exactly `decimals` decimals (0 to 9) and the decimal separator of Format().
    std::string FormatNumber(double value, int decimals) const;

  private:
    const LanguageText_t *_Find(std::string_view key) const;
    std::string _Render(std::string_view key, const Value_t *parameters, size_t count, const Value_t *plural) const;
    std::vector<std::string> _Check();
    void _UpdateFormat();

    Language_t _Reference;
    Language_t _Language;
    Language_t _Accepted; // The texts of _Language that passed the checks.
    LanguageFormat_t _Format;
    uint64_t _Revision = 1;
    // The keys already reported, at most MaxReportedKeys: the keys a view or a value names are not endless, but a value that keeps changing must not
    // grow the set or the log. Past the limit, one last report says that the next ones are not reported.
    static constexpr size_t MaxReportedKeys = 256;
    mutable std::set<std::string, std::less<>> _Missing;
};

// Checks a pattern of "$Format" (Date, Time). Empty when it is valid, the reason otherwise.
std::string CheckDateTimePattern(std::string_view pattern);

// Writes `time` with a pattern of "$Format". An invalid sequence is copied as it is.
std::string FormatDateTime(std::string_view pattern, const std::tm &time);

} // namespace OverlayUi
