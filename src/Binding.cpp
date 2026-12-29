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

#include <OverlayUi/Binding.h>
#include "DiagnosticsInternal.h"

#include <OverlayUi/UiQueue.h>

#include "Names.h"

#include <OverlayUi/Localization.h>

#include <algorithm>

#include <utility>
#include <vector>

namespace OverlayUi
{

namespace
{

using Details::BindingErrorKey_t;
using Details::BindingState_t;

// The kinds of Details::BindingErrorKey_t (0 is "no error").
enum : uint8_t
{
    kSourceUnavailable = 1, // Code: see the SourceCode_e.
    kPathFailed        = 2, // Code: PathStatus_e, Detail: the failed segment.
    kTypeMismatch      = 3, // Code: ValueType_e of the value.
    kConverterRejected = 4,
    kConverterThrew    = 5,
    kSetFailed         = 6, // Code: Status_e.
};

enum SourceCode_e : uint8_t
{
    kNoParent      = 1,
    kNoRoot        = 2,
    kNoRegistry    = 3,
    kViewModelGone = 4,
};

BindingErrorKey_t MakeKey(uint8_t kind, uint8_t code = 0, uint32_t detail = 0)
{
    BindingErrorKey_t key;
    key.Kind   = kind;
    key.Code   = code;
    key.Detail = detail;
    return key;
}

// True when `key` is not what was reported last: records it. The caller then builds the message and reports it.
bool IsNew(BindingErrorKey_t &slot, const BindingErrorKey_t &key)
{
    if (slot == key)
        return false;

    slot = key;
    return true;
}

bool IsSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string Quote(char c)
{
    if (c >= 0x20 && c < 0x7f)
        return std::string("'") + c + "'";
    return "a non printable character";
}

// The keys, by what they set: a key given twice is an error (Binding and Path are the same, so are Source and ViewModel).
enum KeyId_e
{
    kKeyPath,
    kKeyMode,
    kKeySource,
    kKeyConverter,
    kKeyParameter,
    kKeyFallback,
    kKeyCount,
    kKeyUnknown = kKeyCount,
};

KeyId_e KeyIdOf(std::string_view key)
{
    if (key == "Binding" || key == "Path")
        return kKeyPath;
    if (key == "Mode")
        return kKeyMode;
    if (key == "Source" || key == "ViewModel")
        return kKeySource;
    if (key == "Converter")
        return kKeyConverter;
    if (key == "ConverterParameter")
        return kKeyParameter;
    if (key == "Fallback")
        return kKeyFallback;
    return kKeyUnknown;
}

bool EqualsIgnoreCase(std::string_view text, std::string_view lowerCaseWord)
{
    if (text.size() != lowerCaseWord.size())
        return false;

    for (size_t i = 0; i < text.size(); ++i)
    {
        char c = text[i];
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        if (c != lowerCaseWord[i])
            return false;
    }
    return true;
}

// The type of a bare ConverterParameter or Fallback: bool, integer, floating point number, or a string.
Value_t LiteralFromToken(std::string_view token)
{
    if (EqualsIgnoreCase(token, "true"))
        return Value_t(true);
    if (EqualsIgnoreCase(token, "false"))
        return Value_t(false);

    const Value_t text{std::string(token)};
    if (const std::optional<int64_t> integer = text.TryAsInt())
        return Value_t(*integer);

    const char first = token.empty() ? '\0' : token.front();
    if ((first >= '0' && first <= '9') || first == '-' || first == '+' || first == '.')
    {
        if (const std::optional<double> number = text.TryAsDouble())
            return Value_t(*number);
    }
    return text;
}

// The literal as the short form reads it back to the same value.
std::string LiteralText(const Value_t &value)
{
    switch (value.Type())
    {
        case ValueType_e::Bool: return value.AsBool() ? "true" : "false";
        case ValueType_e::Int: return value.AsString();
        case ValueType_e::Double:
        {
            std::string text = value.AsString();
            if (text.find_first_of(".eE") == std::string::npos && text.find_first_not_of("-0123456789") == std::string::npos)
                text += ".0";
            return text;
        }
        default:
        {
            std::string text = "'";
            for (const char c : value.AsString())
            {
                if (c == '\'' || c == '\\')
                    text += '\\';
                text += c;
            }
            text += '\'';
            return text;
        }
    }
}

BindingTextResult_t ErrorResult(std::string message, size_t position)
{
    BindingTextResult_t result;
    result.Kind           = BindingTextKind_e::Error;
    result.Error.Message  = std::move(message);
    result.Error.Position = position;
    return result;
}

bool FailKey(BindingError_t &error, std::string message, size_t position = 0)
{
    error.Message  = std::move(message);
    error.Position = position;
    return false;
}

// A translation key: identifiers joined by dots (Localization.h).
bool ValidTranslationKey(std::string_view key, std::string &error)
{
    if (key.empty())
    {
        error = "expected a translation key after \"Tr\"";
        return false;
    }
    size_t start = 0;
    while (true)
    {
        const size_t dot = key.find('.', start);
        if (!Details::IsValidName(key.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start)))
        {
            error = "\"" + std::string(key) + "\" is not a translation key (identifiers joined by dots)";
            return false;
        }
        if (dot == std::string_view::npos)
            return true;
        start = dot + 1;
    }
}

bool ValidName(std::string_view name)
{
    return Details::IsValidName(name);
}

} // namespace

const char *ToString(BindingMode_e mode) noexcept
{
    switch (mode)
    {
        case BindingMode_e::OneWay: return "OneWay";
        case BindingMode_e::TwoWay: return "TwoWay";
        case BindingMode_e::OneTime: return "OneTime";
    }
    return "OneWay";
}

const char *ToString(BindingSource_e source) noexcept
{
    switch (source)
    {
        case BindingSource_e::Self: return "Self";
        case BindingSource_e::Parent: return "Parent";
        case BindingSource_e::Root: return "Root";
        case BindingSource_e::ViewModel: return "ViewModel";
        case BindingSource_e::Text: return "Text";
    }
    return "Self";
}

const char *ToString(BoundStatus_e status) noexcept
{
    switch (status)
    {
        case BoundStatus_e::Literal: return "Literal";
        case BoundStatus_e::Ok: return "Ok";
        case BoundStatus_e::Unset: return "Unset";
        case BoundStatus_e::Failed: return "Failed";
    }
    return "Failed";
}

const char *ToString(BoundSetStatus_e status) noexcept
{
    switch (status)
    {
        case BoundSetStatus_e::Ok: return "Ok";
        case BoundSetStatus_e::NotBound: return "NotBound";
        case BoundSetStatus_e::NotTwoWay: return "NotTwoWay";
        case BoundSetStatus_e::Unset: return "Unset";
        case BoundSetStatus_e::Failed: return "Failed";
    }
    return "Failed";
}

// ----- BindingSpec_t and its keys ------------------------------------------------------------------------------------------------------

bool operator==(const BindingSpec_t &left, const BindingSpec_t &right)
{
    return left.Path == right.Path && left.Mode == right.Mode && left.Source == right.Source && left.ViewModel == right.ViewModel && left.Text == right.Text && left.Parameters == right.Parameters &&
           left.Plurals == right.Plurals && left.Converter == right.Converter &&
           left.ConverterParameter == right.ConverterParameter && left.Fallback == right.Fallback;
}

bool IsBindingKey(std::string_view key)
{
    return KeyIdOf(key) != kKeyUnknown;
}

bool ApplyBindingKey(BindingSpec_t &spec, std::string_view key, const Value_t &value, BindingError_t &error)
{
    error = {};

    const KeyId_e id = KeyIdOf(key);
    if (id == kKeyUnknown)
        return FailKey(error, "unknown binding key \"" + std::string(key) + "\"");

    // Every key but the parameter and the fallback takes a string.
    if (id != kKeyParameter && id != kKeyFallback && value.Type() != ValueType_e::String)
        return FailKey(error, "\"" + std::string(key) + "\" must be a string, found " + ToString(value.Type()));

    const std::string_view text = value.AsStringView();

    switch (id)
    {
        case kKeyPath:
        {
            PathParseResult_t parsed = Path_t::Parse(text);
            if (!parsed.Ok)
                return FailKey(error, "invalid path: " + parsed.Error, parsed.Position);

            spec.Path = std::move(parsed.Path);
            return true;
        }

        case kKeyMode:
        {
            if (text == "OneWay")
                spec.Mode = BindingMode_e::OneWay;
            else if (text == "TwoWay")
                spec.Mode = BindingMode_e::TwoWay;
            else if (text == "OneTime")
                spec.Mode = BindingMode_e::OneTime;
            else
                return FailKey(error, "unknown Mode \"" + std::string(text) + "\" (expected OneWay, TwoWay or OneTime)");
            return true;
        }

        case kKeySource:
        {
            std::string_view name;
            if (key == "ViewModel")
            {
                name = text;
            }
            else if (text == "Self" || text == "Parent" || text == "Root")
            {
                spec.Source = text == "Self" ? BindingSource_e::Self : (text == "Parent" ? BindingSource_e::Parent : BindingSource_e::Root);
                spec.ViewModel.clear();
                return true;
            }
            else if (text.substr(0, 10) == "ViewModel=")
            {
                name = text.substr(10);
            }
            else if (text == "ViewModel")
            {
                return FailKey(error, "the Source ViewModel needs a name: \"ViewModel=Name\"");
            }
            else
            {
                return FailKey(error, "unknown Source \"" + std::string(text) + "\" (expected Self, Parent, Root or ViewModel=Name)");
            }

            if (!ValidName(name))
                return FailKey(error, "\"" + std::string(name) + "\" is not a valid ViewModel name");

            spec.Source    = BindingSource_e::ViewModel;
            spec.ViewModel = std::string(name);
            return true;
        }

        case kKeyConverter:
        {
            if (!ValidName(text))
                return FailKey(error, "\"" + std::string(text) + "\" is not a valid converter name");

            spec.Converter = std::string(text);
            return true;
        }

        case kKeyParameter:
        case kKeyFallback:
        {
            if (Details::IsBorrowed(value))
                return FailKey(error, "\"" + std::string(key) + "\" must be a scalar, found " + ToString(value.Type()));

            if (id == kKeyParameter)
                spec.ConverterParameter = value;
            else if (value.IsNull())
                spec.Fallback.reset();
            else
                spec.Fallback = value;
            return true;
        }

        default: break;
    }
    return false;
}

// ----- Short form ----------------------------------------------------------------------------------------------------------------------

BindingTextResult_t ParseBindingString(std::string_view text)
{
    BindingTextResult_t result;

    if (text.empty() || text.front() != '{')
    {
        result.Literal.assign(text);
        return result;
    }

    if (text.size() >= 2 && text[1] == '{')
    {
        result.Literal.assign(text.substr(1));
        return result;
    }

    constexpr std::string_view kKeyword = "Binding";
    constexpr std::string_view kTr      = "Tr";

    const size_t size = text.size();
    size_t position   = 1;

    const auto skipSpaces = [&]()
    {
        while (position < size && IsSpace(text[position]))
            ++position;
    };

    skipSpaces();

    // `{Tr Key, Path0, Path1, Plurals=Path}`: a translated text.
    if (text.substr(position, kTr.size()) == kTr && position + kTr.size() < size && IsSpace(text[position + kTr.size()]))
    {
        position += kTr.size();

        // The items: the key, then paths or `Plurals=path`, separated by commas.
        bool firstItem = true;
        while (true)
        {
            skipSpaces();
            const size_t itemStart = position;
            while (position < size && text[position] != ',' && text[position] != '}' && text[position] != '=' && !IsSpace(text[position]))
                ++position;
            std::string_view item = text.substr(itemStart, position - itemStart);
            size_t valueStart     = itemStart;
            bool plurals          = false;

            skipSpaces();
            if (position < size && text[position] == '=')
            {
                if (firstItem || item != "Plurals")
                    return ErrorResult(firstItem ? "expected a translation key after \"Tr\"" : "unknown key \"" + std::string(item) + "\" in {Tr ...} (only Plurals=)",
                                       itemStart);
                if (result.Spec.Plurals)
                    return ErrorResult("\"Plurals\" is given twice", itemStart);
                plurals = true;
                ++position;
                skipSpaces();
                valueStart = position;
                while (position < size && text[position] != ',' && text[position] != '}' && !IsSpace(text[position]))
                    ++position;
                item = text.substr(valueStart, position - valueStart);
            }

            skipSpaces();
            if (position >= size)
                return ErrorResult("missing closing '}'", size);
            if (text[position] != ',' && text[position] != '}')
                return ErrorResult("expected ',' or '}' in {Tr ...}, found " + Quote(text[position]), position);

            if (firstItem)
            {
                std::string error;
                if (!ValidTranslationKey(item, error))
                    return ErrorResult(error, itemStart);
                result.Spec.Text = std::string(item);
            }
            else
            {
                if (item.empty())
                    return ErrorResult(plurals ? "expected a path after \"Plurals=\"" : "expected a path after ','", valueStart);
                PathParseResult_t parsed = Path_t::Parse(item);
                if (!parsed.Ok)
                    return ErrorResult("invalid path: " + parsed.Error, valueStart + parsed.Position);
                if (plurals)
                {
                    result.Spec.Plurals = std::move(parsed.Path);
                }
                else
                {
                    if (result.Spec.Parameters.size() >= 10)
                        return ErrorResult("a translated text has at most 10 parameters", itemStart);
                    result.Spec.Parameters.push_back(std::move(parsed.Path));
                }
            }
            firstItem = false;

            if (text[position] == '}')
                break;
            ++position; // ','
        }
        ++position; // '}'
        if (position != size)
            return ErrorResult("unexpected text after '}'", position);

        result.Spec.Source = BindingSource_e::Text;
        result.Kind        = BindingTextKind_e::Binding;
        return result;
    }

    if (text.substr(position, kKeyword.size()) != kKeyword ||
        (position + kKeyword.size() < size && !IsSpace(text[position + kKeyword.size()]) && text[position + kKeyword.size()] != '}'))
        return ErrorResult("expected \"Binding\" or \"Tr\" after '{' (a literal that starts with a brace is written \"{{\")", position < size ? position : size);
    position += kKeyword.size();

    bool seen[kKeyCount] = {};
    bool first           = true;
    bool afterComma      = false;

    while (true)
    {
        skipSpaces();
        if (position >= size)
            return ErrorResult("missing closing '}'", size);

        if (text[position] == '}')
        {
            if (afterComma)
                return ErrorResult("expected a key after ','", position);
            ++position;
            break;
        }

        // An item: `Key=value`, or, first only, a path.
        const size_t tokenStart = position;
        while (position < size && text[position] != '=' && text[position] != ',' && text[position] != '}')
        {
            if (text[position] == '{' || text[position] == '\'' || text[position] == '"')
                return ErrorResult("unexpected " + Quote(text[position]) + " in a key or a path", position);
            ++position;
        }
        if (position >= size)
            return ErrorResult("missing closing '}'", size);

        size_t tokenEnd = position;
        while (tokenEnd > tokenStart && IsSpace(text[tokenEnd - 1]))
            --tokenEnd;
        const std::string_view token = text.substr(tokenStart, tokenEnd - tokenStart);

        std::string_view key;
        Value_t value;
        size_t valueOffset = 0;

        if (text[position] == '=')
        {
            if (token.empty())
                return ErrorResult("expected a key before '='", position);

            key = token;
            if (KeyIdOf(key) == kKeyUnknown)
                return ErrorResult("unknown binding key \"" + std::string(key) + "\"", tokenStart);

            const KeyId_e id = KeyIdOf(key);
            if (seen[id])
                return ErrorResult("\"" + std::string(key) + "\" is given twice", tokenStart);
            seen[id] = true;

            ++position; // '='
            skipSpaces();
            if (position >= size)
                return ErrorResult("missing closing '}'", size);

            if (text[position] == '\'' || text[position] == '"')
            {
                const char quote   = text[position];
                const size_t start = position;
                ++position;

                std::string unquoted;
                bool closed = false;
                while (position < size)
                {
                    const char c = text[position];
                    if (c == quote)
                    {
                        ++position;
                        closed = true;
                        break;
                    }

                    if (c == '\\')
                    {
                        if (position + 1 >= size || (text[position + 1] != '\\' && text[position + 1] != '\'' && text[position + 1] != '"'))
                            return ErrorResult("invalid escape sequence: only \\\\, \\' and \\\" are known", position);
                        unquoted += text[position + 1];
                        position += 2;
                        continue;
                    }

                    unquoted += c;
                    ++position;
                }

                if (!closed)
                    return ErrorResult("unterminated quoted value", start);

                skipSpaces();
                if (position >= size)
                    return ErrorResult("missing closing '}'", size);
                if (text[position] != ',' && text[position] != '}')
                    return ErrorResult("expected ',' or '}' after the quoted value, found " + Quote(text[position]), position);

                value       = Value_t(std::move(unquoted));
                valueOffset = start + 1;
            }
            else
            {
                const size_t start = position;
                while (position < size && text[position] != ',' && text[position] != '}')
                {
                    if (text[position] == '{')
                        return ErrorResult("unexpected '{' in a value: quote the value", position);
                    ++position;
                }
                if (position >= size)
                    return ErrorResult("missing closing '}'", size);

                size_t end = position;
                while (end > start && IsSpace(text[end - 1]))
                    --end;
                if (end == start)
                    return ErrorResult("expected a value after '='", start);

                const std::string_view raw = text.substr(start, end - start);
                value                      = id == kKeyParameter || id == kKeyFallback ? LiteralFromToken(raw) : Value_t(std::string(raw));
                valueOffset                = start;
            }
        }
        else
        {
            // No '=': the path, which is only allowed first.
            if (!first)
                return ErrorResult("expected \"Key=value\", found \"" + std::string(token) + "\"", tokenStart);
            if (token.empty())
                return ErrorResult("expected a path or \"Key=value\"", position);

            key            = "Binding";
            seen[kKeyPath] = true;
            value          = Value_t(std::string(token));
            valueOffset    = tokenStart;
        }

        BindingError_t error;
        if (!ApplyBindingKey(result.Spec, key, value, error))
            return ErrorResult(std::move(error.Message), valueOffset + error.Position);

        first      = false;
        afterComma = false;
        if (position < size && text[position] == ',')
        {
            ++position;
            afterComma = true;
        }
    }

    if (position != size)
        return ErrorResult("unexpected text after '}'", position);

    result.Kind = BindingTextKind_e::Binding;
    return result;
}

// ----- Binding_t -----------------------------------------------------------------------------------------------------------------------

BindingCreateResult_t Binding_t::Create(const BindingSpec_t &spec, const ConverterRegistry_t *converters)
{
    BindingCreateResult_t result;

    const auto fail = [&result](std::string message)
    {
        result.Error.Message = std::move(message);
        return result;
    };

    if (spec.Source == BindingSource_e::ViewModel)
    {
        if (!ValidName(spec.ViewModel))
            return fail("the Source ViewModel needs a valid ViewModel name");
    }
    else if (!spec.ViewModel.empty())
    {
        return fail("a ViewModel name is given but the Source is " + std::string(ToString(spec.Source)));
    }

    std::shared_ptr<const Localization_t> localization;
    if (spec.Source == BindingSource_e::Text)
    {
        std::string error;
        if (!ValidTranslationKey(spec.Text, error))
            return fail(error);
        if (spec.Mode != BindingMode_e::OneWay || !spec.Path.IsEmpty() || !spec.Converter.empty() || !spec.ConverterParameter.IsNull() || spec.Fallback)
            return fail("a translated text {Tr ...} takes no path, Mode, Converter or Fallback");
        if (spec.Parameters.size() > 10)
            return fail("a translated text has at most 10 parameters");
        if (converters == nullptr || converters->Localization() == nullptr)
            return fail("{Tr " + spec.Text + "}: there is no localization (the converter registry has none)");
        localization = converters->Localization();
    }
    else if (!spec.Text.empty() || !spec.Parameters.empty() || spec.Plurals)
    {
        return fail("a translation key or its parameters are given but the Source is " + std::string(ToString(spec.Source)));
    }

    std::shared_ptr<const Converter_t> converter;
    if (!spec.Converter.empty())
    {
        if (!ValidName(spec.Converter))
            return fail("\"" + spec.Converter + "\" is not a valid converter name");
        if (converters == nullptr)
            return fail("unknown converter \"" + spec.Converter + "\" (no converter registry)");

        converter = converters->Find(spec.Converter);
        if (converter == nullptr)
            return fail("unknown converter \"" + spec.Converter + "\"");

        if (spec.Mode == BindingMode_e::TwoWay && !converter->HasConvertBack())
            return fail("the converter \"" + spec.Converter + "\" has no inverse conversion, so it cannot be used by a TwoWay binding");
    }
    else if (!spec.ConverterParameter.IsNull())
    {
        return fail("a ConverterParameter is given without a Converter");
    }

    if (spec.Mode == BindingMode_e::TwoWay && (spec.Path.IsEmpty() || spec.Path.SegmentKind(spec.Path.SegmentCount() - 1) != PathSegmentKind_e::Member))
        return fail("a TwoWay binding needs a path that ends with a member of a ViewModel (\"" + spec.Path.Text() + "\" cannot be written)");

    std::shared_ptr<Binding_t> binding(new Binding_t());
    binding->_Spec      = spec;
    binding->_Converter = std::move(converter);
    binding->_Localization = std::move(localization);

    result.Ok      = true;
    result.Binding = std::move(binding);
    return result;
}

std::string Binding_t::Describe() const
{
    if (_Spec.Source == BindingSource_e::Text)
    {
        std::string text = "{Tr " + _Spec.Text;
        for (const Path_t &parameter : _Spec.Parameters)
            text += ", " + (parameter.IsEmpty() ? std::string(".") : parameter.Text());
        if (_Spec.Plurals)
            text += ", Plurals=" + (_Spec.Plurals->IsEmpty() ? std::string(".") : _Spec.Plurals->Text());
        return text + "}";
    }

    std::vector<std::string> items;
    if (!_Spec.Path.IsEmpty())
        items.push_back(_Spec.Path.Text());
    if (_Spec.Mode != BindingMode_e::OneWay)
        items.push_back(std::string("Mode=") + ToString(_Spec.Mode));
    if (_Spec.Source == BindingSource_e::ViewModel)
        items.push_back("ViewModel=" + _Spec.ViewModel);
    else if (_Spec.Source != BindingSource_e::Self)
        items.push_back(std::string("Source=") + ToString(_Spec.Source));
    if (!_Spec.Converter.empty())
        items.push_back("Converter=" + _Spec.Converter);
    if (!_Spec.ConverterParameter.IsNull())
        items.push_back("ConverterParameter=" + LiteralText(_Spec.ConverterParameter));
    if (_Spec.Fallback)
        items.push_back("Fallback=" + LiteralText(*_Spec.Fallback));

    std::string text = "{Binding";
    for (size_t i = 0; i < items.size(); ++i)
    {
        text += i == 0 ? " " : ", ";
        text += items[i];
    }
    text += '}';
    return text;
}

bool Binding_t::_ResolveSource(const BindingContext_t &context, const Value_t *&root, Value_t &holder, std::shared_ptr<ViewModel_t> &keepAlive, BindingErrorKey_t &error) const
{
    switch (_Spec.Source)
    {
        case BindingSource_e::Self: root = &context.Self; return true; // A null Self is "nothing to read" (a selection that is empty), not an error.

        case BindingSource_e::Parent:
            if (context.Parent.IsNull())
            {
                error = MakeKey(kSourceUnavailable, kNoParent);
                return false;
            }
            root = &context.Parent;
            return true;

        case BindingSource_e::Root:
            if (context.Root.IsNull())
            {
                error = MakeKey(kSourceUnavailable, kNoRoot);
                return false;
            }
            root = &context.Root;
            return true;

        case BindingSource_e::ViewModel:
            if (context.Registry == nullptr)
            {
                error = MakeKey(kSourceUnavailable, kNoRegistry);
                return false;
            }

            // The registry hands out a shared_ptr: it keeps the ViewModel alive for this call only, and is not stored.
            keepAlive = context.Registry->Find(_Spec.ViewModel);
            if (keepAlive == nullptr)
            {
                error = MakeKey(kSourceUnavailable, kViewModelGone);
                return false;
            }
            holder = Value_t::FromViewModel(keepAlive.get());
            root   = &holder;
            return true;

        case BindingSource_e::Text: root = &context.Self; return true; // Read goes to _ReadText.
    }
    return false;
}

std::string Binding_t::_SourceMessage(const BindingErrorKey_t &key) const
{
    switch (key.Code)
    {
        case kNoParent: return "Source=Parent: there is no parent data context";
        case kNoRoot: return "Source=Root: there is no root data context";
        case kNoRegistry: return "ViewModel=" + _Spec.ViewModel + ": there is no ViewModel registry to look it up";
        default: return "ViewModel \"" + _Spec.ViewModel + "\" is not registered, or was destroyed";
    }
}

void Binding_t::_Emit(const std::string &cause) const
{
    std::string message;
    if (!_Spec.Origin.empty())
    {
        message += _Spec.Origin;
        message += ": ";
    }
    message += Describe();
    message += ": ";
    message += cause;

    Details::ReportBindingDiagnostic(_Spec.Origin, message);
    ReportUiError(message.c_str());
}

BindingRead_t Binding_t::_ReadText(const BindingContext_t &context, BindingState_t &state) const
{
    BindingRead_t read;

    // Each path from the data context; null (or a null on the way) leaves its value null. The detail of the error key is the parameter (the plural
    // value is 10) and the failed segment.
    const auto resolve = [&](const Path_t &path, uint32_t index, Value_t &value) -> bool
    {
        PathResult_t resolved = path.Resolve(context.Self);
        if (resolved.Ok())
        {
            value = std::move(resolved.Value);
            return true;
        }
        if (resolved.Status == PathStatus_e::NullValue)
            return true;

        const BindingErrorKey_t key = MakeKey(kPathFailed, static_cast<uint8_t>(resolved.Status), (index << 16) | static_cast<uint32_t>(resolved.FailedSegment));
        if (IsNew(state.Read, key))
        {
            const std::string which = index == 10 ? std::string("Plurals") : "the parameter {" + std::to_string(index) + "}";
            _Emit("cannot read " + which + ": " + path.DescribeFailure(resolved.Status, resolved.FailedSegment));
        }
        return false;
    };

    Value_t parameters[10];
    const size_t count = std::min<size_t>(_Spec.Parameters.size(), 10);
    for (size_t i = 0; i < count; ++i)
    {
        if (!resolve(_Spec.Parameters[i], static_cast<uint32_t>(i), parameters[i]))
        {
            read.Status = BindingReadStatus_e::Failed;
            return read;
        }
    }

    Value_t plural;
    if (_Spec.Plurals && !resolve(*_Spec.Plurals, 10, plural))
    {
        read.Status = BindingReadStatus_e::Failed;
        return read;
    }

    read.Status = BindingReadStatus_e::Ok;
    read.Value  = Value_t(_Localization->Translate(_Spec.Text, parameters, count, _Spec.Plurals && !plural.IsNull() ? &plural : nullptr));
    return read;
}

BindingRead_t Binding_t::Read(const BindingContext_t &context, BindingState_t &state) const
{
    AssertInAnyUiQueue();

    if (_Spec.Source == BindingSource_e::Text)
        return _ReadText(context, state);

    BindingRead_t read;

    const Value_t *root = nullptr;
    Value_t holder;
    std::shared_ptr<ViewModel_t> keepAlive;
    BindingErrorKey_t key;

    if (!_ResolveSource(context, root, holder, keepAlive, key))
    {
        if (IsNew(state.Read, key))
            _Emit("cannot read: " + _SourceMessage(key));
        read.Status = BindingReadStatus_e::Failed;
        return read;
    }

    PathResult_t resolved = _Spec.Path.Resolve(*root);
    if (!resolved.Ok())
    {
        if (resolved.Status == PathStatus_e::NullValue)
        {
            state.Read  = {};
            read.Status = BindingReadStatus_e::Unset;
            return read;
        }

        key = MakeKey(kPathFailed, static_cast<uint8_t>(resolved.Status), static_cast<uint32_t>(resolved.FailedSegment));
        if (IsNew(state.Read, key))
            _Emit("cannot read: " + _Spec.Path.DescribeFailure(resolved.Status, resolved.FailedSegment));
        read.Status = BindingReadStatus_e::Failed;
        return read;
    }

    if (resolved.Value.IsNull())
    {
        state.Read  = {};
        read.Status = BindingReadStatus_e::Unset;
        return read;
    }

    if (_Converter == nullptr)
    {
        read.Status = BindingReadStatus_e::Ok;
        read.Value  = std::move(resolved.Value);
        return read;
    }

    ConversionResult_t converted = _Converter->Convert(resolved.Value, _Spec.ConverterParameter);
    if (!converted.Ok())
    {
        key = MakeKey(converted.Status == ConversionStatus_e::Threw ? kConverterThrew : kConverterRejected, static_cast<uint8_t>(resolved.Value.Type()));
        if (IsNew(state.Read, key))
        {
            if (converted.Status == ConversionStatus_e::Threw)
                _Emit("the converter \"" + _Converter->Name() + "\" threw: " + converted.Error);
            else
                _Emit("the converter \"" + _Converter->Name() + "\" rejected the value (type " + ToString(resolved.Value.Type()) + ")");
        }
        read.Status = BindingReadStatus_e::Failed;
        return read;
    }

    if (converted.Value.IsNull())
    {
        state.Read  = {};
        read.Status = BindingReadStatus_e::Unset;
        return read;
    }

    read.Status = BindingReadStatus_e::Ok;
    read.Value  = std::move(converted.Value);
    return read;
}

void Binding_t::RejectRead(BindingState_t &state, const Value_t &value, const char *targetType) const
{
    const BindingErrorKey_t key = MakeKey(kTypeMismatch, static_cast<uint8_t>(value.Type()));
    if (!IsNew(state.Read, key))
        return;

    std::string cause = std::string("the value (type ") + ToString(value.Type()) + ") cannot be converted to " + targetType;
    if (_Converter != nullptr)
        cause += " (after the converter \"" + _Converter->Name() + "\")";
    _Emit("cannot read: " + cause);
}

BoundSetStatus_e Binding_t::Write(const BindingContext_t &context, const Value_t &value, BindingState_t &state) const
{
    AssertInAnyUiQueue();

    if (_Spec.Mode != BindingMode_e::TwoWay)
        return BoundSetStatus_e::NotTwoWay;

    const Value_t *root = nullptr;
    Value_t holder;
    std::shared_ptr<ViewModel_t> keepAlive;
    BindingErrorKey_t key;

    if (!_ResolveSource(context, root, holder, keepAlive, key))
    {
        if (IsNew(state.Write, key))
            _Emit("cannot write: " + _SourceMessage(key));
        return BoundSetStatus_e::Failed;
    }

    const Value_t *toWrite = &value;
    Value_t converted;
    if (_Converter != nullptr)
    {
        ConversionResult_t back = _Converter->ConvertBack(value, _Spec.ConverterParameter);
        if (!back.Ok())
        {
            key = MakeKey(back.Status == ConversionStatus_e::Threw ? kConverterThrew : kConverterRejected, static_cast<uint8_t>(value.Type()));
            if (IsNew(state.Write, key))
            {
                if (back.Status == ConversionStatus_e::Threw)
                    _Emit("cannot write: the inverse of the converter \"" + _Converter->Name() + "\" threw: " + back.Error);
                else
                    _Emit("cannot write: the inverse of the converter \"" + _Converter->Name() + "\" rejected the value (type " + ToString(value.Type()) + ")");
            }
            return BoundSetStatus_e::Failed;
        }

        converted = std::move(back.Value);
        toWrite   = &converted;
    }

    const PathSetResult_t written = _Spec.Path.Set(*root, *toWrite);
    if (written.Path == PathStatus_e::NullValue)
    {
        state.Write = {};
        return BoundSetStatus_e::Unset;
    }

    if (written.Path != PathStatus_e::Ok)
    {
        key = MakeKey(kPathFailed, static_cast<uint8_t>(written.Path), static_cast<uint32_t>(written.FailedSegment));
        if (IsNew(state.Write, key))
            _Emit("cannot write: " + _Spec.Path.DescribeFailure(written.Path, written.FailedSegment));
        return BoundSetStatus_e::Failed;
    }

    if (written.Set != Status_e::Ok)
    {
        key = MakeKey(kSetFailed, static_cast<uint8_t>(written.Set));
        if (IsNew(state.Write, key))
            _Emit(std::string("cannot write: the property answered ") + ToString(written.Set) + " (" + _Spec.Path.Text() + ")");
        return BoundSetStatus_e::Failed;
    }

    state.Write = {};
    return BoundSetStatus_e::Ok;
}

} // namespace OverlayUi
