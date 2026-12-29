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

#include <OverlayUi/ControlRegistry.h>

#include <OverlayUi/Log.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/ViewLoader.h>

#include "Json.h"
#include "Names.h"
#include "controls/BuiltIns.h"

#include <algorithm>
#include <charconv>
#include <cstdio>

namespace OverlayUi
{

const char *ToString(PropertyType_e type) noexcept
{
    switch (type)
    {
        case PropertyType_e::Bool: return "Bool";
        case PropertyType_e::Int: return "Int";
        case PropertyType_e::Double: return "Double";
        case PropertyType_e::String: return "String";
        case PropertyType_e::Image: return "Image";
        case PropertyType_e::Any: return "Any";
        case PropertyType_e::Vec2: return "Vec2";
        case PropertyType_e::Enum: return "Enum";
        case PropertyType_e::Flags: return "Flags";
        case PropertyType_e::Control: return "Control";
        case PropertyType_e::Controls: return "Controls";
    }
    return "Any";
}

// ----- LoadContext_t ---------------------------------------------------------------------------------------------------------------------

void LoadContext_t::Fail(LoadErrorKind_e kind, std::string message, std::string_view token) const
{
    if (_Errors == nullptr)
        return;

    LoadError_t error;
    error.Kind    = kind;
    error.Pointer = token.empty() ? _Pointer : AppendPointer(_Pointer, token);
    error.Message = std::move(message);
    _Errors->push_back(std::move(error));
}

LoadContext_t LoadContext_t::Below(std::string_view token) const
{
    return LoadContext_t(_Converters, _Errors, AppendPointer(_Pointer, token), _CustomRenderers, _Svgs);
}

LoadContext_t LoadContext_t::Below(size_t index) const
{
    return LoadContext_t(_Converters, _Errors, AppendPointer(_Pointer, index), _CustomRenderers, _Svgs);
}

// ----- FreeProperties_t --------------------------------------------------------------------------------------------------------------------

const FreeProperties_t::Entry_t *FreeProperties_t::Find(std::string_view name) const
{
    for (const Entry_t &entry : _Entries)
    {
        if (entry.Name == name)
            return &entry;
    }
    return nullptr;
}

Value_t FreeProperties_t::Get(std::string_view name, const BindingContext_t &context) const
{
    const Entry_t *entry = Find(name);
    return entry == nullptr ? Value_t() : entry->Value.Get(context);
}

BoundSetStatus_e FreeProperties_t::Set(std::string_view name, const BindingContext_t &context, const Value_t &value) const
{
    const Entry_t *entry = Find(name);
    return entry == nullptr ? BoundSetStatus_e::NotBound : entry->Value.Set(context, value);
}

void FreeProperties_t::Add(std::string name, Bound_t<Value_t> value)
{
    _Entries.push_back(Entry_t{std::move(name), std::move(value)});
}

// ----- Helpers of the accessors ----------------------------------------------------------------------------------------------------------

namespace Details
{

namespace
{

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        text.remove_suffix(1);
    return text;
}

std::string NameList(const std::vector<std::pair<std::string, int64_t>> &names)
{
    std::string list;
    for (const auto &entry : names)
    {
        if (!list.empty())
            list += ", ";
        list += entry.first;
    }
    return list;
}

const std::pair<std::string, int64_t> *FindName(std::string_view name, const std::vector<std::pair<std::string, int64_t>> &names)
{
    for (const auto &entry : names)
    {
        if (entry.first == name)
            return &entry;
    }
    return nullptr;
}

std::optional<float> ParseFloat(std::string_view text)
{
    const std::optional<double> number = Value_t(text).TryAsDouble();
    if (!number)
        return std::nullopt;
    return static_cast<float>(*number);
}

} // namespace

std::string ExpectedMessage(const char *expected, const DocValue_t &value)
{
    return std::string("expected a ") + expected + ", got " + (value.IsString() ? "the String \"" + value.GetString() + "\"" : std::string("a ") + ToString(value.Kind()));
}

bool IsBindingObject(const DocValue_t &value)
{
    return value.IsObject() && (value.Find("Binding") != nullptr || value.Find("Path") != nullptr);
}

bool RejectBinding(const DocValue_t &value, const LoadContext_t &context)
{
    const bool isBinding = IsBindingObject(value) || (value.IsString() && ParseBindingString(value.GetString()).IsBinding());
    if (isBinding)
        context.Fail(LoadErrorKind_e::NotBindable, "this property cannot be bound (write \"{{\" for a literal brace)");
    return isBinding;
}

bool ParseBindingObject(const DocValue_t &object, const LoadContext_t &context, BindingSpec_t &spec)
{
    if (!IsBindingObject(object))
    {
        context.Fail(LoadErrorKind_e::InvalidValue, "an object value must be a binding, with a \"Binding\" member");
        return false;
    }

    bool ok = true;
    for (const DocMember_t &member : object.Members())
    {
        if (!IsBindingKey(member.Key))
        {
            context.Fail(LoadErrorKind_e::InvalidBinding, "unknown binding key \"" + member.Key + "\"", member.Key);
            ok = false;
            continue;
        }

        const std::optional<Value_t> value = member.Value.ToValue();
        if (!value)
        {
            context.Fail(LoadErrorKind_e::InvalidBinding, ExpectedMessage("scalar", member.Value), member.Key);
            ok = false;
            continue;
        }

        BindingError_t error;
        if (!ApplyBindingKey(spec, member.Key, *value, error))
        {
            std::string message = error.Message;
            if (error.Position != 0)
                message += " (at byte " + std::to_string(error.Position) + ")";
            context.Fail(LoadErrorKind_e::InvalidBinding, std::move(message), member.Key);
            ok = false;
        }
    }

    spec.Origin = context.Pointer();
    return ok;
}

std::optional<std::string> LiteralText(const std::string &text, const LoadContext_t &context)
{
    BindingTextResult_t parsed = ParseBindingString(text);
    switch (parsed.Kind)
    {
        case BindingTextKind_e::Literal: return std::move(parsed.Literal);
        case BindingTextKind_e::Binding: context.Fail(LoadErrorKind_e::NotBindable, "this property cannot be bound (write \"{{\" for a literal brace)"); break;
        case BindingTextKind_e::Error:
            context.Fail(LoadErrorKind_e::InvalidBinding, "malformed binding: " + parsed.Error.Message + " (at byte " + std::to_string(parsed.Error.Position) + ")");
            break;
    }
    return std::nullopt;
}

std::optional<ImVec2> ParseVec2(const DocValue_t &value, const LoadContext_t &context)
{
    if (RejectBinding(value, context))
        return std::nullopt;

    if (value.IsArray() && value.Items().size() == 2 && value.Items()[0].IsNumber() && value.Items()[1].IsNumber())
        return ImVec2(static_cast<float>(value.Items()[0].GetDouble()), static_cast<float>(value.Items()[1].GetDouble()));

    if (value.IsString())
    {
        const std::string &text = value.GetString();
        const size_t comma      = text.find(',');
        std::optional<float> x  = comma == std::string::npos ? std::nullopt : ParseFloat(Trim(std::string_view(text).substr(0, comma)));
        std::optional<float> y  = comma == std::string::npos ? std::nullopt : ParseFloat(Trim(std::string_view(text).substr(comma + 1)));
        if (x && y)
            return ImVec2(*x, *y);
    }

    context.Fail(LoadErrorKind_e::InvalidValue, ExpectedMessage("pair of numbers [x, y]", value));
    return std::nullopt;
}

std::optional<int64_t> ParseEnum(const DocValue_t &value, const std::vector<std::pair<std::string, int64_t>> &names, const LoadContext_t &context)
{
    if (RejectBinding(value, context))
        return std::nullopt;

    if (value.IsString())
    {
        if (const auto *entry = FindName(value.GetString(), names))
            return entry->second;
        context.Fail(LoadErrorKind_e::InvalidValue, "\"" + value.GetString() + "\" is not one of: " + NameList(names));
        return std::nullopt;
    }

    context.Fail(LoadErrorKind_e::InvalidValue, ExpectedMessage("String", value) + " (one of: " + NameList(names) + ")");
    return std::nullopt;
}

std::optional<int64_t> ParseFlags(const DocValue_t &value, const std::vector<std::pair<std::string, int64_t>> &names, const LoadContext_t &context)
{
    if (RejectBinding(value, context))
        return std::nullopt;

    int64_t flags = 0;
    bool ok       = true;

    const auto add = [&](std::string_view name, const LoadContext_t &where)
    {
        if (const auto *entry = FindName(name, names))
        {
            flags |= entry->second;
            return;
        }
        where.Fail(LoadErrorKind_e::InvalidValue, "\"" + std::string(name) + "\" is not one of: " + NameList(names));
        ok = false;
    };

    if (value.IsArray())
    {
        for (size_t i = 0; i < value.Items().size(); ++i)
        {
            const DocValue_t &item = value.Items()[i];
            if (item.IsString())
                add(item.GetString(), context.Below(i));
            else
            {
                context.Below(i).Fail(LoadErrorKind_e::InvalidValue, ExpectedMessage("String", item));
                ok = false;
            }
        }
    }
    else if (value.IsString())
    {
        std::string_view rest = value.GetString();
        while (true)
        {
            const size_t bar            = rest.find('|');
            const std::string_view name = Trim(rest.substr(0, bar));
            if (!name.empty())
                add(name, context);
            if (bar == std::string_view::npos)
                break;
            rest.remove_prefix(bar + 1);
        }
    }
    else
    {
        context.Fail(LoadErrorKind_e::InvalidValue, ExpectedMessage("array of names", value));
        return std::nullopt;
    }

    if (!ok)
        return std::nullopt;
    return flags;
}

std::string EnumName(int64_t value, const std::vector<std::pair<std::string, int64_t>> &names)
{
    for (const auto &entry : names)
    {
        if (entry.second == value)
            return entry.first;
    }
    return std::to_string(value);
}

std::string FlagsText(int64_t value, const std::vector<std::pair<std::string, int64_t>> &names)
{
    std::string text;
    int64_t covered = 0;
    for (const auto &entry : names)
    {
        // A name for several bits (NoDecoration) is shown only when none of its bits was shown yet.
        if (entry.second != 0 && (value & entry.second) == entry.second && (covered & entry.second) == 0)
        {
            if (!text.empty())
                text += '|';
            text += entry.first;
            covered |= entry.second;
        }
    }
    return text;
}

std::string DescribeVec2(const ImVec2 &value)
{
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "[%g, %g]", static_cast<double>(value.x), static_cast<double>(value.y));
    return buffer;
}

std::shared_ptr<const PreparedValue_t> WrapTemplate(std::shared_ptr<const ControlDesc_t> description)
{
    return std::make_shared<PreparedOf_t<std::shared_ptr<const ControlDesc_t>>>(std::move(description));
}

// ----- Base properties --------------------------------------------------------------------------------------------------------------------

struct ControlAccess_t
{
    static void Declare(TypeBuilderCore_t &builder)
    {
        builder.Add("Name", PropertyKind_e::Value, PropertyType_e::String, false, nullptr)
            .Describe("Identifier of the control, unique in its view (or template instance): ImGui identifier and key of its saved state");
        builder.Add("Class", PropertyKind_e::Value, PropertyType_e::String, false, nullptr)
            .Describe("Style classes, separated by spaces (selectors \".name\" of the style sheets)");
        builder.Add("Opacity", PropertyKind_e::Value, PropertyType_e::Double, true, std::make_shared<BoundAccessor_t<Control_t, float>>(&Control_t::_Opacity, Bound_t<float>(1.0f)))
            .Describe("Bindable opacity multiplied with the enclosing style");
        builder.Add("Visible", PropertyKind_e::Value, PropertyType_e::Bool, true, std::make_shared<BoundAccessor_t<Control_t, bool>>(&Control_t::_Visible, Bound_t<bool>(true)))
            .Describe("An invisible control and its children are not drawn");
        builder
            .Add(
                "DataContext",
                PropertyKind_e::Value,
                PropertyType_e::Any,
                true,
                std::make_shared<BoundAccessor_t<Control_t, Value_t>>(&Control_t::_DataContext, Bound_t<Value_t>()))
            .Describe("Replaces the data context of the control and its children");
        // Kept by the description, like Name and Class: a literal block of declarations (Style.h), resolved by the loader.
        builder.Add("Style", PropertyKind_e::Value, PropertyType_e::Any, false, nullptr)
            .Describe("Inline style: an object of style declarations (colors, metrics, Opacity, Font), the highest layer of the cascade");
    }
};

void DeclareBaseProperties(TypeBuilderCore_t &builder)
{
    ControlAccess_t::Declare(builder);
}

// ----- TypeBuilderCore_t ------------------------------------------------------------------------------------------------------------------

TypeBuilderCore_t::TypeBuilderCore_t(std::string name, ControlType_t::Factory_t factory)
    : _Type(new ControlType_t())
{
    _Type->_Name    = std::move(name);
    _Type->_Factory = std::move(factory);
}

PropertyInfo_t &TypeBuilderCore_t::Add(std::string_view name, PropertyKind_e kind, PropertyType_e type, bool bindable, std::shared_ptr<const PropertyAccessor_t> accessor)
{
    if (_Error.empty())
    {
        if (!IsValidName(name))
            _Error = "property \"" + std::string(name) + "\" is not a valid name";
        else if (name == "Type")
            _Error = "\"Type\" is reserved";
        else if (_Type->Find(name) != nullptr)
            _Error = "property \"" + std::string(name) + "\" is declared twice";
    }

    auto info       = std::make_unique<PropertyInfo_t>();
    info->_Name     = std::string(name);
    info->_Kind     = kind;
    info->_Type     = type;
    info->_Bindable = bindable;
    info->_Accessor = std::move(accessor);
    if (kind == PropertyKind_e::Content || kind == PropertyKind_e::Children)
        info->_Slot = _Type->_SlotCount++;

    PropertyInfo_t &result = *info;
    _Type->_Properties.push_back(std::move(info));
    return result;
}

PropertyInfo_t &
TypeBuilderCore_t::Add(std::string_view name, std::vector<std::pair<std::string, int64_t>> names, PropertyType_e type, std::shared_ptr<const PropertyAccessor_t> accessor)
{
    PropertyInfo_t &info = Add(name, PropertyKind_e::Value, type, false, std::move(accessor));
    info._EnumNames      = std::move(names);
    return info;
}

void TypeBuilderCore_t::SetFreeProperties(std::shared_ptr<const FreePropertiesAccessor_t> accessor, std::string description)
{
    if (_Type->_Free != nullptr && _Error.empty())
        _Error = "free properties are declared twice";

    _Type->_Free            = std::move(accessor);
    _Type->_FreeDescription = std::move(description);
}

std::shared_ptr<const ControlType_t> TypeBuilderCore_t::Finish()
{
    if (!_Error.empty() || _Type == nullptr)
        return nullptr;

    if (!IsValidName(_Type->_Name))
    {
        _Error = "\"" + _Type->_Name + "\" is not a valid type name";
        return nullptr;
    }

    for (const auto &property : _Type->_Properties)
    {
        if (property->_Accessor != nullptr && property->_Kind == PropertyKind_e::Value)
            property->_PreparedDefault = property->_Accessor->PrepareDefault();
    }
    return std::shared_ptr<const ControlType_t>(_Type.release());
}

} // namespace Details

// ----- PropertyInfo_t, ControlType_t -----------------------------------------------------------------------------------------------------

DocValue_t PropertyInfo_t::DescribeDefault() const
{
    if (_Kind != PropertyKind_e::Value)
        return DocValue_t();
    if (_Accessor == nullptr)
        return _Name == "Style" ? DocValue_t::Object() : DocValue_t::String(std::string());
    return _Accessor->DescribeDefault();
}

const PropertyInfo_t *ControlType_t::Find(std::string_view name) const
{
    for (const auto &property : _Properties)
    {
        if (property->Name() == name)
            return property.get();
    }
    return nullptr;
}

namespace
{

Details::Json_t DescribeType(const ControlType_t &type)
{
    using Details::Json_t;

    Json_t properties = Json_t::array();
    for (const auto &property : type.Properties())
    {
        Json_t item;
        item["Name"] = property->Name();
        item["Type"] = ToString(property->Type());
        if (property->Kind() == PropertyKind_e::Value)
        {
            item["Bindable"] = property->IsBindable();
            item["Required"] = property->IsRequired();
            if (!property->IsRequired())
                item["Default"] = Details::ToJson(property->DescribeDefault());
            if (!property->EnumNames().empty())
            {
                Json_t names = Json_t::array();
                for (const auto &entry : property->EnumNames())
                    names.push_back(entry.first);
                item["Values"] = std::move(names);
            }
        }
        else
        {
            item["Content"]  = property->Kind() == PropertyKind_e::Template ? "Template" : property->Kind() == PropertyKind_e::Children ? "Children" : "Content";
            item["Required"] = property->IsRequired();
        }
        if (!property->Description().empty())
            item["Description"] = property->Description();
        properties.push_back(std::move(item));
    }

    Json_t description;
    description["Type"]       = type.Name();
    description["Properties"] = std::move(properties);
    if (type.AcceptsFreeProperties())
    {
        // Other members are accepted: literals (booleans, numbers, strings) or bindings, read by the control.
        Json_t freeProperties;
        freeProperties["Type"] = "Any";
        if (!type.FreePropertiesDescription().empty())
            freeProperties["Description"] = type.FreePropertiesDescription();
        description["FreeProperties"] = std::move(freeProperties);
    }
    return description;
}

} // namespace

std::string ControlType_t::Describe() const
{
    try
    {
        return Details::DumpJson(DescribeType(*this));
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
        return "{}";
    }
}

// ----- ControlRegistry_t ----------------------------------------------------------------------------------------------------------------

ControlRegistry_t::ControlRegistry_t(bool registerBuiltIns)
{
    if (registerBuiltIns)
        Details::RegisterBuiltInControls(*this);
}

ControlRegistry_t::~ControlRegistry_t() = default;

bool ControlRegistry_t::Register(std::shared_ptr<const ControlType_t> type, const std::string &declarationError)
{
    AssertInAnyUiQueue();

    if (type == nullptr)
    {
        OVERLAYUI_ERROR("ControlRegistry: control type not registered: %s", declarationError.c_str());
        return false;
    }

    if (Find(type->Name()) != nullptr)
    {
        OVERLAYUI_ERROR("ControlRegistry: control type \"%s\" is already registered", type->Name().c_str());
        return false;
    }

    _Types.push_back(std::move(type));
    return true;
}

bool ControlRegistry_t::Unregister(std::string_view name)
{
    AssertInAnyUiQueue();

    const auto it = std::find_if(_Types.begin(), _Types.end(), [name](const auto &type) { return type->Name() == name; });
    if (it == _Types.end())
        return false;
    _Types.erase(it);
    return true;
}

std::shared_ptr<const ControlType_t> ControlRegistry_t::Find(std::string_view name) const
{
    AssertInAnyUiQueue();

    for (const auto &type : _Types)
    {
        if (type->Name() == name)
            return type;
    }
    return nullptr;
}

std::vector<std::string> ControlRegistry_t::Names() const
{
    AssertInAnyUiQueue();

    std::vector<std::string> names;
    names.reserve(_Types.size());
    for (const auto &type : _Types)
        names.push_back(type->Name());
    return names;
}

std::string ControlRegistry_t::Describe() const
{
    AssertInAnyUiQueue();

    try
    {
        Details::Json_t controls = Details::Json_t::array();
        for (const auto &type : _Types)
            controls.push_back(DescribeType(*type));

        Details::Json_t root;
        root["Controls"] = std::move(controls);
        return Details::DumpJson(root);
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
        return "{}";
    }
}

} // namespace OverlayUi
