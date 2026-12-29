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

#include <OverlayUi/Localization.h>

#include <OverlayUi/UiQueue.h>

#include "CharConv.h"
#include "Json.h"
#include "Names.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <utility>

namespace OverlayUi
{

namespace
{

constexpr size_t kMaxParameters = 10;

// ----- Templates -------------------------------------------------------------------------------------------------------------------------

// The parameters a text uses (bit i: `{i}`), or false when the text is malformed (`error` says why).
bool ScanTemplate(std::string_view text, uint32_t &used, std::string &error)
{
    used = 0;
    for (size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        if (c == '}')
        {
            if (i + 1 < text.size() && text[i + 1] == '}')
            {
                ++i;
                continue;
            }
            error = "a lone '}' (write \"}}\" for a brace)";
            return false;
        }
        if (c != '{')
            continue;
        if (i + 1 < text.size() && text[i + 1] == '{')
        {
            ++i;
            continue;
        }

        // `{d}` or `{d:Fd}`.
        if (i + 2 < text.size() && text[i + 1] >= '0' && text[i + 1] <= '9' && text[i + 2] == '}')
        {
            used |= 1u << (text[i + 1] - '0');
            i += 2;
            continue;
        }
        if (i + 5 < text.size() && text[i + 1] >= '0' && text[i + 1] <= '9' && text[i + 2] == ':' && text[i + 3] == 'F' && text[i + 4] >= '0' &&
            text[i + 4] <= '9' && text[i + 5] == '}')
        {
            used |= 1u << (text[i + 1] - '0');
            i += 5;
            continue;
        }
        error = "a malformed parameter at byte " + std::to_string(i) + " (expected {0} to {9}, {0:F2}, or \"{{\" for a brace)";
        return false;
    }
    return true;
}

// The printf conversions of a text (`%.2f`, `%d`), each as written; `%%` is not one. A '%' that does not start a valid conversion is not one either.
std::vector<std::string> PrintfConversions(std::string_view text)
{
    std::vector<std::string> conversions;
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] != '%')
            continue;
        if (i + 1 < text.size() && text[i + 1] == '%')
        {
            ++i;
            continue;
        }

        size_t j = i + 1;
        while (j < text.size() && std::string_view("-+ #0").find(text[j]) != std::string_view::npos)
            ++j;
        while (j < text.size() && ((text[j] >= '0' && text[j] <= '9') || text[j] == '*'))
            ++j;
        if (j < text.size() && text[j] == '.')
        {
            ++j;
            while (j < text.size() && ((text[j] >= '0' && text[j] <= '9') || text[j] == '*'))
                ++j;
        }
        while (j < text.size() && std::string_view("hljztL").find(text[j]) != std::string_view::npos)
            ++j;
        if (j < text.size() && std::string_view("diouxXeEfFgGaAcspn").find(text[j]) != std::string_view::npos)
        {
            conversions.emplace_back(text.substr(i, j + 1 - i));
            i = j;
        }
    }
    return conversions;
}

std::string WithSeparator(std::string text, std::string_view separator)
{
    if (separator == ".")
        return text;
    const size_t point = text.find('.');
    if (point != std::string::npos)
        text.replace(point, 1, separator);
    return text;
}

// A parameter as a text: ToString, with the decimal separator for a Double. Empty for what has no text.
std::string ParameterText(const Value_t &value, std::string_view separator)
{
    std::optional<std::string> text = value.TryAsString();
    if (!text)
        return {};
    if (value.Type() == ValueType_e::Double)
        return WithSeparator(std::move(*text), separator);
    return std::move(*text);
}

// The text with its parameters. The text was checked by ScanTemplate (a malformed sequence is copied as it is).
std::string Render(std::string_view text, const Value_t *parameters, size_t count, std::string_view separator)
{
    std::string out;
    out.reserve(text.size() + 16);
    for (size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        if ((c == '{' || c == '}') && i + 1 < text.size() && text[i + 1] == c)
        {
            out += c;
            ++i;
            continue;
        }
        if (c == '{' && i + 2 < text.size() && text[i + 1] >= '0' && text[i + 1] <= '9')
        {
            const size_t index = static_cast<size_t>(text[i + 1] - '0');
            if (text[i + 2] == '}')
            {
                if (index < count)
                    out += ParameterText(parameters[index], separator);
                i += 2;
                continue;
            }
            if (i + 5 < text.size() && text[i + 2] == ':' && text[i + 3] == 'F' && text[i + 4] >= '0' && text[i + 4] <= '9' && text[i + 5] == '}')
            {
                if (index < count)
                {
                    const ValueType_e type = parameters[index].Type();
                    if (type == ValueType_e::Int || type == ValueType_e::Double)
                        out += WithSeparator(Details::FormatFixed(parameters[index].AsDouble(), text[i + 4] - '0'), separator);
                }
                i += 5;
                continue;
            }
        }
        out += c;
    }
    return out;
}

// The variant a value chooses ("Other" without one).
const std::string &ChooseVariant(const LanguageText_t &text, const Value_t *plural)
{
    if (plural == nullptr || text.Exact.empty())
        return text.Text;

    std::optional<int64_t> number;
    if (plural->Type() == ValueType_e::Int)
    {
        number = plural->AsInt();
    }
    else if (plural->Type() == ValueType_e::Double)
    {
        const double value = plural->AsDouble();
        if (std::isfinite(value) && std::floor(value) == value && std::abs(value) < 9.0e15)
            number = static_cast<int64_t>(value);
    }
    if (number)
    {
        for (const auto &variant : text.Exact)
        {
            if (variant.first == *number)
                return variant.second;
        }
    }
    return text.Text;
}

bool ValidKeySegment(std::string_view name)
{
    return Details::IsValidName(name);
}

std::string Pointer(const std::string &parent, const std::string &name)
{
    std::string escaped;
    for (const char c : name)
    {
        if (c == '~')
            escaped += "~0";
        else if (c == '/')
            escaped += "~1";
        else
            escaped += c;
    }
    return parent + "/" + escaped;
}

// The integer of a variant name "=<integer>".
std::optional<int64_t> VariantNumber(std::string_view name)
{
    if (name.size() < 2 || name.front() != '=')
        return std::nullopt;
    int64_t number    = 0;
    const char *first = name.data() + 1;
    const char *last  = name.data() + name.size();
    const auto result = std::from_chars(first, last, number);
    if (result.ec != std::errc() || result.ptr != last)
        return std::nullopt;
    return number;
}

bool IsVariants(const Details::Json_t &object)
{
    if (!object.is_object() || !object.contains("Other"))
        return false;
    for (auto it = object.begin(); it != object.end(); ++it)
    {
        if (!it.value().is_string())
            return false;
        if (it.key() != "Other" && !VariantNumber(it.key()))
            return false;
    }
    return true;
}

void Append(std::string &out, int value, int width)
{
    std::string digits = std::to_string(value);
    if (static_cast<int>(digits.size()) < width)
        out.append(static_cast<size_t>(width) - digits.size(), '0');
    out += digits;
}

} // namespace

// ----- Patterns of dates and times ---------------------------------------------------------------------------------------------------------

std::string CheckDateTimePattern(std::string_view pattern)
{
    for (size_t i = 0; i < pattern.size(); ++i)
    {
        if (pattern[i] != '%')
            continue;
        if (i + 1 >= pattern.size())
            return "a '%' at the end (write \"%%\" for a percent sign)";
        if (std::string_view("YymdeHIMSp%").find(pattern[i + 1]) == std::string_view::npos)
            return std::string("unknown sequence %") + pattern[i + 1] + " (known: %Y %y %m %d %e %H %I %M %S %p %%)";
        ++i;
    }
    return {};
}

std::string FormatDateTime(std::string_view pattern, const std::tm &time)
{
    std::string out;
    for (size_t i = 0; i < pattern.size(); ++i)
    {
        if (pattern[i] != '%' || i + 1 >= pattern.size())
        {
            out += pattern[i];
            continue;
        }

        const char code = pattern[++i];
        switch (code)
        {
            case 'Y': out += std::to_string(time.tm_year + 1900); break;
            case 'y': Append(out, ((time.tm_year + 1900) % 100 + 100) % 100, 2); break;
            case 'm': Append(out, time.tm_mon + 1, 2); break;
            case 'd': Append(out, time.tm_mday, 2); break;
            case 'e': Append(out, time.tm_mday, 1); break;
            case 'H': Append(out, time.tm_hour, 2); break;
            case 'I': Append(out, time.tm_hour % 12 == 0 ? 12 : time.tm_hour % 12, 2); break;
            case 'M': Append(out, time.tm_min, 2); break;
            case 'S': Append(out, time.tm_sec, 2); break;
            case 'p': out += time.tm_hour < 12 ? "AM" : "PM"; break;
            case '%': out += '%'; break;
            default:
                out += '%';
                out += code;
                break;
        }
    }
    return out;
}

// ----- Language_t ---------------------------------------------------------------------------------------------------------------------

struct LanguageParser_t
{
    LanguageParseResult_t &Result;

    void Warn(const std::string &pointer, const std::string &message) { Result.Warnings.push_back((pointer.empty() ? "/" : pointer) + ": " + message); }

    void Format(const Details::Json_t &object, const std::string &pointer)
    {
        if (!object.is_object())
        {
            Warn(pointer, "\"$Format\" must be an object; ignored");
            return;
        }

        LanguageFormat_t &format = Result.Language._Format;
        for (auto it = object.begin(); it != object.end(); ++it)
        {
            const std::string memberPointer = Pointer(pointer, it.key());
            if (it.key() != "Date" && it.key() != "Time" && it.key() != "DecimalSeparator")
            {
                Warn(memberPointer, "unknown setting (known: Date, Time, DecimalSeparator); ignored");
                continue;
            }
            if (!it.value().is_string())
            {
                Warn(memberPointer, "must be a string; ignored");
                continue;
            }

            const std::string value = it.value().get<std::string>();
            if (it.key() == "DecimalSeparator")
            {
                if (value.empty() || value.size() > 4 || value.find_first_of("0123456789{}%") != std::string::npos)
                {
                    Warn(memberPointer, "must be one character that is not a digit, a brace or '%'; ignored");
                    continue;
                }
                format.DecimalSeparator = value;
                continue;
            }

            const std::string error = CheckDateTimePattern(value);
            if (!error.empty())
            {
                Warn(memberPointer, error + "; ignored");
                continue;
            }
            (it.key() == "Date" ? format.Date : format.Time) = value;
        }
    }

    void Text(const std::string &key, const std::string &pointer, LanguageText_t text)
    {
        std::string error;
        uint32_t used = 0;
        if (!ScanTemplate(text.Text, used, error))
        {
            Warn(pointer, error + "; ignored");
            return;
        }
        for (const auto &variant : text.Exact)
        {
            if (!ScanTemplate(variant.second, used, error))
            {
                Warn(pointer, "variant =" + std::to_string(variant.first) + ": " + error + "; ignored");
                return;
            }
        }
        Result.Language._Texts[key] = std::move(text);
    }

    void Section(const Details::Json_t &object, const std::string &prefix, const std::string &pointer, bool top)
    {
        for (auto it = object.begin(); it != object.end(); ++it)
        {
            const std::string &name         = it.key();
            const std::string memberPointer = Pointer(pointer, name);

            if (top && name == "$Format")
            {
                Format(it.value(), memberPointer);
                continue;
            }
            if (!ValidKeySegment(name))
            {
                Warn(memberPointer, "a name must be an identifier (letters, digits, '_', not starting with a digit); ignored");
                continue;
            }

            const std::string key = prefix.empty() ? name : prefix + "." + name;
            const Details::Json_t &value = it.value();
            if (value.is_string())
            {
                Text(key, memberPointer, LanguageText_t{value.get<std::string>(), {}});
            }
            else if (IsVariants(value))
            {
                LanguageText_t text;
                for (auto variant = value.begin(); variant != value.end(); ++variant)
                {
                    if (variant.key() == "Other")
                        text.Text = variant.value().get<std::string>();
                    else
                        text.Exact.emplace_back(*VariantNumber(variant.key()), variant.value().get<std::string>());
                }
                Text(key, memberPointer, std::move(text));
            }
            else if (value.is_object())
            {
                Section(value, key, memberPointer, false);
            }
            else
            {
                Warn(memberPointer, "must be a text (a string), a section or variants (an object); ignored");
            }
        }
    }
};

LanguageParseResult_t Language_t::Parse(std::string_view json)
{
    LanguageParseResult_t result;

    Details::Json_t document = Details::Json_t::parse(json.begin(), json.end(), nullptr, false);
    if (document.is_discarded())
    {
        result.Error = "the document is not valid JSON";
        return result;
    }
    if (!document.is_object())
    {
        result.Error = "the root of a language must be an object";
        return result;
    }

    LanguageParser_t parser{result};
    parser.Section(document, std::string(), std::string(), true);
    result.Ok = true;
    return result;
}

const LanguageText_t *Language_t::Find(std::string_view key) const
{
    const auto it = _Texts.find(key);
    return it == _Texts.end() ? nullptr : &it->second;
}

std::vector<std::string> Language_t::Keys() const
{
    std::vector<std::string> keys;
    keys.reserve(_Texts.size());
    for (const auto &entry : _Texts)
        keys.push_back(entry.first);
    return keys;
}

// ----- Localization_t -----------------------------------------------------------------------------------------------------------------

Localization_t::Localization_t() = default;

std::vector<std::string> Localization_t::SetReference(Language_t reference)
{
    AssertInAnyUiQueue();
    _Reference = std::move(reference);
    _Missing.clear();
    return _Check();
}

std::vector<std::string> Localization_t::SetLanguage(Language_t language)
{
    AssertInAnyUiQueue();
    _Language = std::move(language);
    return _Check();
}

void Localization_t::ClearLanguage()
{
    AssertInAnyUiQueue();
    _Language = Language_t();
    _Check();
}

std::vector<std::string> Localization_t::_Check()
{
    std::vector<std::string> reports;

    _Accepted = Language_t();
    for (const auto &entry : _Language._Texts)
    {
        const std::string &key          = entry.first;
        const LanguageText_t *reference = _Reference.Find(key);
        if (reference == nullptr)
        {
            reports.push_back(key + ": not a key of the reference language; ignored");
            continue;
        }

        uint32_t allowed = 0, used = 0, scanned = 0;
        std::string error;
        ScanTemplate(reference->Text, allowed, error);
        for (const auto &variant : reference->Exact)
        {
            ScanTemplate(variant.second, scanned, error);
            allowed |= scanned;
        }

        const std::vector<std::string> conversions = PrintfConversions(reference->Text);
        const auto check = [&](const std::string &text, const std::string &what) -> bool
        {
            if (!ScanTemplate(text, used, error))
            {
                reports.push_back(key + what + ": " + error + "; the reference text is used");
                return false;
            }
            if ((used & ~allowed) != 0)
            {
                reports.push_back(key + what + ": uses a parameter that the reference text does not have; the reference text is used");
                return false;
            }
            if (!conversions.empty() && PrintfConversions(text) != conversions)
            {
                std::string expected;
                for (const std::string &conversion : conversions)
                    expected += (expected.empty() ? "" : " ") + conversion;
                reports.push_back(key + what + ": must contain the conversions " + expected + ", in this order; the reference text is used");
                return false;
            }
            return true;
        };

        bool ok = check(entry.second.Text, std::string());
        for (const auto &variant : entry.second.Exact)
            ok = ok && check(variant.second, " (variant =" + std::to_string(variant.first) + ")");
        if (ok)
            _Accepted._Texts.emplace(key, entry.second);
    }

    _UpdateFormat();
    ++_Revision;
    return reports;
}

void Localization_t::_UpdateFormat()
{
    const LanguageFormat_t defaults;
    const auto pick = [](const std::string &language, const std::string &reference, const std::string &fallback) -> const std::string &
    { return !language.empty() ? language : (!reference.empty() ? reference : fallback); };

    _Format.Date             = pick(_Language.Format().Date, _Reference.Format().Date, defaults.Date);
    _Format.Time             = pick(_Language.Format().Time, _Reference.Format().Time, defaults.Time);
    _Format.DecimalSeparator = pick(_Language.Format().DecimalSeparator, _Reference.Format().DecimalSeparator, defaults.DecimalSeparator);
}

const LanguageText_t *Localization_t::_Find(std::string_view key) const
{
    if (const LanguageText_t *text = _Accepted.Find(key))
        return text;
    return _Reference.Find(key);
}

bool Localization_t::Has(std::string_view key) const
{
    AssertInAnyUiQueue();
    return _Find(key) != nullptr;
}

std::string Localization_t::_Render(std::string_view key, const Value_t *parameters, size_t count, const Value_t *plural) const
{
    const LanguageText_t *text = _Find(key);
    if (text == nullptr)
    {
        if (_Missing.size() < MaxReportedKeys && _Missing.find(key) == _Missing.end())
        {
            _Missing.emplace(key);
            std::string message = "no language has the text \"" + std::string(key) + "\"";
            if (_Missing.size() == MaxReportedKeys)
                message += " (" + std::to_string(MaxReportedKeys) + " keys reported: the next missing keys are not reported)";
            ReportUiError(message.c_str());
        }
        return std::string(key);
    }

    const std::string &chosen = ChooseVariant(*text, plural);
    return Render(chosen, parameters, std::min(count, kMaxParameters), _Format.DecimalSeparator);
}

std::string Localization_t::Tr(std::string_view key) const
{
    AssertInAnyUiQueue();
    return _Render(key, nullptr, 0, nullptr);
}

std::string Localization_t::Tr(std::string_view key, const std::vector<Value_t> &parameters) const
{
    AssertInAnyUiQueue();
    return _Render(key, parameters.data(), parameters.size(), nullptr);
}

std::string Localization_t::TrPlural(std::string_view key, int64_t plural, const std::vector<Value_t> &parameters) const
{
    AssertInAnyUiQueue();
    const Value_t value(plural);
    return _Render(key, parameters.data(), parameters.size(), &value);
}

std::string Localization_t::Translate(std::string_view key, const Value_t *parameters, size_t count, const Value_t *plural) const
{
    AssertInAnyUiQueue();
    return _Render(key, parameters, count, plural);
}

std::optional<std::string> Localization_t::Convert(const Value_t &value, const Value_t &parameter) const
{
    AssertInAnyUiQueue();

    if (parameter.Type() != ValueType_e::String)
        return std::nullopt;

    std::string_view key = parameter.AsStringView();
    std::string chosenKey;
    const size_t placeholder = key.find("{0}");
    if (placeholder != std::string_view::npos)
    {
        // One name: the value chooses a key under the prefix of the view, never another key of the language.
        const std::optional<std::string> text = value.TryAsString();
        if (!text || !Details::IsValidName(*text))
            return std::nullopt;
        chosenKey.assign(key.substr(0, placeholder));
        chosenKey += *text;
        chosenKey.append(key.substr(placeholder + 3));
        key = chosenKey;
    }
    return _Render(key, &value, 1, nullptr);
}

std::string Localization_t::FormatDate(const std::tm &time) const
{
    AssertInAnyUiQueue();
    return FormatDateTime(_Format.Date, time);
}

std::string Localization_t::FormatTime(const std::tm &time) const
{
    AssertInAnyUiQueue();
    return FormatDateTime(_Format.Time, time);
}

std::string Localization_t::FormatNumber(double value, int decimals) const
{
    AssertInAnyUiQueue();
    return WithSeparator(Details::FormatFixed(value, std::clamp(decimals, 0, 9)), _Format.DecimalSeparator);
}

} // namespace OverlayUi
