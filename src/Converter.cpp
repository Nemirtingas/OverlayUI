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

#include <OverlayUi/Converter.h>

#include <OverlayUi/Log.h>
#include <OverlayUi/UiQueue.h>

#include "Names.h"
#include "CharConv.h"

#include <algorithm>
#include <charconv>
#include <exception>
#include <system_error>
#include <utility>

namespace OverlayUi
{

namespace
{

// ----- Built-in converters -------------------------------------------------------------------------------------------------------------

std::optional<Value_t> NotConvert(const Value_t &value, const Value_t &)
{
    const std::optional<bool> boolean = value.TryAsBool();
    if (!boolean)
        return std::nullopt;
    return Value_t(!*boolean);
}

std::optional<Value_t> ToStringConvert(const Value_t &value, const Value_t &)
{
    const ValueType_e type = value.Type();
    if (type != ValueType_e::Bool && type != ValueType_e::Int && type != ValueType_e::Double && type != ValueType_e::String)
        return std::nullopt;

    std::optional<std::string> text = value.TryAsString();
    if (!text)
        return std::nullopt;
    return Value_t(std::move(*text));
}

// Appends `value` with exactly `decimals` decimals, always with a point and without locale.
bool AppendFixed(std::string &out, double value, int decimals)
{
    out += Details::FormatFixed(value, decimals);
    return true;
}

std::optional<Value_t> FormatConvert(const Value_t &value, const Value_t &parameter)
{
    if (parameter.Type() != ValueType_e::String)
        return std::nullopt;

    const ValueType_e type = value.Type();
    if (type != ValueType_e::Bool && type != ValueType_e::Int && type != ValueType_e::Double && type != ValueType_e::String)
        return std::nullopt;

    const std::string_view format = parameter.AsStringView();
    std::string text;
    text.reserve(format.size() + 16);

    for (size_t i = 0; i < format.size(); ++i)
    {
        const char c = format[i];
        if (c == '}')
        {
            if (i + 1 < format.size() && format[i + 1] == '}')
            {
                text += '}';
                ++i;
                continue;
            }
            return std::nullopt; // A lone '}'.
        }

        if (c != '{')
        {
            text += c;
            continue;
        }

        if (i + 1 < format.size() && format[i + 1] == '{')
        {
            text += '{';
            ++i;
            continue;
        }

        // `{0}` or `{0:F<digit>}`.
        if (format.compare(i, 3, "{0}") == 0)
        {
            const std::optional<std::string> converted = value.TryAsString();
            if (!converted)
                return std::nullopt;
            text += *converted;
            i += 2;
            continue;
        }

        if (format.compare(i, 4, "{0:F") == 0)
        {
            if (i + 6 > format.size() || format[i + 4] < '0' || format[i + 4] > '9' || format[i + 5] != '}')
                return std::nullopt;
            if (type != ValueType_e::Int && type != ValueType_e::Double)
                return std::nullopt;

            const std::optional<double> number = value.TryAsDouble();
            if (!number || !AppendFixed(text, *number, format[i + 4] - '0'))
                return std::nullopt;
            i += 5;
            continue;
        }

        return std::nullopt; // `{1}`, `{0:X}`, an unclosed brace...
    }

    return Value_t(std::move(text));
}

std::optional<bool> IsEmptyValue(const Value_t &value)
{
    switch (value.Type())
    {
        case ValueType_e::String: return value.AsStringView().empty();
        case ValueType_e::List: return value.AsList()->Count() == 0;
        case ValueType_e::Image: return !value.AsImage().IsValid();
        default: return std::nullopt;
    }
}

std::optional<Value_t> IsEmptyConvert(const Value_t &value, const Value_t &)
{
    const std::optional<bool> empty = IsEmptyValue(value);
    if (!empty)
        return std::nullopt;
    return Value_t(*empty);
}

std::optional<Value_t> IsNotEmptyConvert(const Value_t &value, const Value_t &)
{
    const std::optional<bool> empty = IsEmptyValue(value);
    if (!empty)
        return std::nullopt;
    return Value_t(!*empty);
}

std::optional<Value_t> EqualsConvert(const Value_t &value, const Value_t &parameter)
{
    if (parameter.IsNull())
        return std::nullopt;

    if (value.Type() == parameter.Type())
        return Value_t(value == parameter);

    // Another type: the parameter is converted to the type of the value.
    switch (value.Type())
    {
        case ValueType_e::Bool:
        {
            const std::optional<bool> other = parameter.TryAsBool();
            return Value_t(other && *other == value.AsBool());
        }
        case ValueType_e::Int:
        {
            const std::optional<int64_t> other = parameter.TryAsInt();
            return Value_t(other && *other == value.AsInt());
        }
        case ValueType_e::Double:
        {
            const std::optional<double> other = parameter.TryAsDouble();
            return Value_t(other && *other == value.AsDouble());
        }
        case ValueType_e::String:
        {
            const std::optional<std::string> other = parameter.TryAsString();
            return Value_t(other && *other == value.AsStringView());
        }
        default: return Value_t(false); // Images, lists, ViewModels and commands only equal themselves.
    }
}

} // namespace

const char *ToString(ConversionStatus_e status) noexcept
{
    switch (status)
    {
        case ConversionStatus_e::Ok: return "Ok";
        case ConversionStatus_e::Rejected: return "Rejected";
        case ConversionStatus_e::Threw: return "Threw";
    }
    return "Rejected";
}

// ----- Converter_t ---------------------------------------------------------------------------------------------------------------------

Converter_t::Converter_t(std::string name, Function_t convert, Function_t convertBack)
    : _Name(std::move(name))
    , _Convert(std::move(convert))
    , _ConvertBack(std::move(convertBack))
{
}

ConversionResult_t Converter_t::_Run(const Function_t &function, const Value_t &value, const Value_t &parameter)
{
    ConversionResult_t result;
    if (!function)
        return result;

    try
    {
        std::optional<Value_t> converted = function(value, parameter);
        if (converted)
        {
            result.Status = ConversionStatus_e::Ok;
            result.Value  = std::move(*converted);
        }
    }
    catch (const std::exception &e)
    {
        result.Status = ConversionStatus_e::Threw;
        result.Error  = e.what();
    }
    catch (...)
    {
        result.Status = ConversionStatus_e::Threw;
        result.Error  = "unknown exception";
    }
    return result;
}

ConversionResult_t Converter_t::Convert(const Value_t &value, const Value_t &parameter) const
{
    return _Run(_Convert, value, parameter);
}

ConversionResult_t Converter_t::ConvertBack(const Value_t &value, const Value_t &parameter) const
{
    return _Run(_ConvertBack, value, parameter);
}

// ----- ConverterRegistry_t -------------------------------------------------------------------------------------------------------------

ConverterRegistry_t::ConverterRegistry_t(bool registerBuiltIns)
{
    if (!registerBuiltIns)
        return;

    _Add("Not", &NotConvert, &NotConvert);
    _Add("ToString", &ToStringConvert, &ToStringConvert);
    _Add("Format", &FormatConvert, {});
    _Add("IsEmpty", &IsEmptyConvert, {});
    _Add("IsNotEmpty", &IsNotEmptyConvert, {});
    _Add("Equals", &EqualsConvert, {});
}

ConverterRegistry_t::~ConverterRegistry_t() = default;

bool ConverterRegistry_t::_Add(std::string_view name, Converter_t::Function_t convert, Converter_t::Function_t convertBack)
{
    if (!Details::IsValidName(name) || !convert)
    {
        OVERLAYUI_ERROR("ConverterRegistry: cannot register \"%.*s\": invalid name or empty function", static_cast<int>(name.size()), name.data());
        return false;
    }

    const auto it = std::find_if(_Converters.begin(), _Converters.end(), [name](const std::shared_ptr<const Converter_t> &converter) { return converter->Name() == name; });
    if (it != _Converters.end())
    {
        OVERLAYUI_ERROR("ConverterRegistry: cannot register \"%.*s\": a converter is already registered under this name", static_cast<int>(name.size()), name.data());
        return false;
    }

    _Converters.push_back(std::make_shared<const Converter_t>(std::string(name), std::move(convert), std::move(convertBack)));
    return true;
}

bool ConverterRegistry_t::Register(std::string_view name, Converter_t::Function_t convert, Converter_t::Function_t convertBack)
{
    AssertInAnyUiQueue();
    return _Add(name, std::move(convert), std::move(convertBack));
}

bool ConverterRegistry_t::Unregister(std::string_view name)
{
    AssertInAnyUiQueue();

    const auto it = std::find_if(_Converters.begin(), _Converters.end(), [name](const std::shared_ptr<const Converter_t> &converter) { return converter->Name() == name; });
    if (it == _Converters.end())
        return false;

    _Converters.erase(it);
    return true;
}

std::shared_ptr<const Converter_t> ConverterRegistry_t::Find(std::string_view name) const
{
    AssertInAnyUiQueue();

    for (const std::shared_ptr<const Converter_t> &converter : _Converters)
    {
        if (converter->Name() == name)
            return converter;
    }
    return nullptr;
}

std::vector<std::string> ConverterRegistry_t::Names() const
{
    AssertInAnyUiQueue();

    std::vector<std::string> names;
    names.reserve(_Converters.size());
    for (const std::shared_ptr<const Converter_t> &converter : _Converters)
        names.push_back(converter->Name());
    return names;
}

} // namespace OverlayUi
