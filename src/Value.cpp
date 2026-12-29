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

#include "CharConv.h"

#include <OverlayUi/Value.h>

#include <charconv>
#include <cmath>
#include <system_error>

namespace OverlayUi
{

namespace
{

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

// std::from_chars accepts a minus sign but not a plus sign.
std::string_view SkipPlus(std::string_view text)
{
    if (text.size() > 1 && text.front() == '+' && text[1] != '-' && text[1] != '+')
        text.remove_prefix(1);
    return text;
}

std::optional<int64_t> ParseInt(std::string_view text)
{
    text = SkipPlus(text);
    if (text.empty())
        return std::nullopt;

    int64_t value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, 10);
    if (result.ec != std::errc() || result.ptr != text.data() + text.size())
        return std::nullopt;

    return value;
}

std::optional<double> ParseDouble(std::string_view text)
{
    text = SkipPlus(text);
    if (text.empty())
        return std::nullopt;

    return Details::ParseDecimal(text);
}

} // namespace

const char *ToString(ValueType_e type) noexcept
{
    switch (type)
    {
        case ValueType_e::Null: return "Null";
        case ValueType_e::Bool: return "Bool";
        case ValueType_e::Int: return "Int";
        case ValueType_e::Double: return "Double";
        case ValueType_e::String: return "String";
        case ValueType_e::Image: return "Image";
        case ValueType_e::List: return "List";
        case ValueType_e::ViewModel: return "ViewModel";
        case ValueType_e::Command: return "Command";
    }
    return "Null";
}

Value_t Value_t::FromList(const IList_t *list)
{
    Value_t value;
    if (list != nullptr)
        value._Data.emplace<const IList_t *>(list);
    return value;
}

Value_t Value_t::FromViewModel(ViewModel_t *viewModel)
{
    Value_t value;
    if (viewModel != nullptr)
        value._Data.emplace<ViewModel_t *>(viewModel);
    return value;
}

Value_t Value_t::FromCommand(const Command_t *command)
{
    Value_t value;
    if (command != nullptr)
        value._Data.emplace<const Command_t *>(command);
    return value;
}

std::optional<bool> Value_t::TryAsBool() const
{
    switch (Type())
    {
        case ValueType_e::Bool: return std::get<bool>(_Data);
        case ValueType_e::Int: return std::get<int64_t>(_Data) != 0;
        case ValueType_e::Double:
        {
            const double value = std::get<double>(_Data);
            if (!std::isfinite(value))
                return std::nullopt;
            return value != 0.0;
        }
        case ValueType_e::String:
        {
            const std::string &text = std::get<std::string>(_Data);
            if (EqualsIgnoreCase(text, "true") || text == "1")
                return true;
            if (EqualsIgnoreCase(text, "false") || text == "0")
                return false;
            return std::nullopt;
        }
        default: return std::nullopt;
    }
}

std::optional<int64_t> Value_t::TryAsInt() const
{
    switch (Type())
    {
        case ValueType_e::Bool: return std::get<bool>(_Data) ? 1 : 0;
        case ValueType_e::Int: return std::get<int64_t>(_Data);
        case ValueType_e::Double:
        {
            const double value = std::get<double>(_Data);
            // The range is [-2^63, 2^63): 2^63 itself is exactly representable as a double and does not fit.
            constexpr double kLimit = 9223372036854775808.0;
            if (!std::isfinite(value) || value != std::trunc(value) || value < -kLimit || value >= kLimit)
                return std::nullopt;
            return static_cast<int64_t>(value);
        }
        case ValueType_e::String: return ParseInt(std::get<std::string>(_Data));
        default: return std::nullopt;
    }
}

std::optional<double> Value_t::TryAsDouble() const
{
    switch (Type())
    {
        case ValueType_e::Bool: return std::get<bool>(_Data) ? 1.0 : 0.0;
        case ValueType_e::Int: return static_cast<double>(std::get<int64_t>(_Data));
        case ValueType_e::Double: return std::get<double>(_Data);
        case ValueType_e::String: return ParseDouble(std::get<std::string>(_Data));
        default: return std::nullopt;
    }
}

std::optional<std::string> Value_t::TryAsString() const
{
    switch (Type())
    {
        case ValueType_e::String: return std::get<std::string>(_Data);
        case ValueType_e::Bool: return std::string(std::get<bool>(_Data) ? "true" : "false");
        case ValueType_e::Int:
        {
            char buffer[32];
            const auto result = std::to_chars(buffer, buffer + sizeof(buffer), std::get<int64_t>(_Data));
            return std::string(buffer, result.ptr);
        }
        case ValueType_e::Double:
        {
            return Details::FormatShortest(std::get<double>(_Data));
        }
        default: return std::nullopt;
    }
}

std::string Value_t::AsString(std::string fallback) const
{
    if (std::optional<std::string> text = TryAsString())
        return std::move(*text);
    return fallback;
}

std::string_view Value_t::AsStringView() const
{
    if (const std::string *text = std::get_if<std::string>(&_Data))
        return *text;
    return {};
}

ImageRef_t Value_t::AsImage() const
{
    if (const ImageRef_t *image = std::get_if<ImageRef_t>(&_Data))
        return *image;
    return {};
}

const IList_t *Value_t::AsList() const
{
    if (const IList_t *const *list = std::get_if<const IList_t *>(&_Data))
        return *list;
    return nullptr;
}

ViewModel_t *Value_t::AsViewModel() const
{
    if (ViewModel_t *const *viewModel = std::get_if<ViewModel_t *>(&_Data))
        return *viewModel;
    return nullptr;
}

const Command_t *Value_t::AsCommand() const
{
    if (const Command_t *const *command = std::get_if<const Command_t *>(&_Data))
        return *command;
    return nullptr;
}

} // namespace OverlayUi
