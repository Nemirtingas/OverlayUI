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

#include <OverlayUi/Document.h>

#include "Json.h"

#include <cmath>
#include <limits>
#include <utility>

namespace OverlayUi
{

const char *ToString(DocKind_e kind) noexcept
{
    switch (kind)
    {
        case DocKind_e::Null: return "Null";
        case DocKind_e::Bool: return "Bool";
        case DocKind_e::Int: return "Int";
        case DocKind_e::Double: return "Double";
        case DocKind_e::String: return "String";
        case DocKind_e::Array: return "Array";
        case DocKind_e::Object: return "Object";
    }
    return "Null";
}

const char *ToString(LoadErrorKind_e kind) noexcept
{
    switch (kind)
    {
        case LoadErrorKind_e::Syntax: return "Syntax";
        case LoadErrorKind_e::Limit: return "Limit";
        case LoadErrorKind_e::UnknownType: return "UnknownType";
        case LoadErrorKind_e::UnknownProperty: return "UnknownProperty";
        case LoadErrorKind_e::InvalidValue: return "InvalidValue";
        case LoadErrorKind_e::NotBindable: return "NotBindable";
        case LoadErrorKind_e::MissingProperty: return "MissingProperty";
        case LoadErrorKind_e::InvalidBinding: return "InvalidBinding";
        case LoadErrorKind_e::DuplicateName: return "DuplicateName";
        case LoadErrorKind_e::Failed: return "Failed";
    }
    return "Failed";
}

std::string LoadError_t::ToString() const
{
    std::string text = Pointer.empty() ? std::string("(document)") : Pointer;
    text += ": ";
    text += Message;
    return text;
}

// ----- DocValue_t ------------------------------------------------------------------------------------------------------------------------

DocValue_t DocValue_t::Bool(bool value)
{
    DocValue_t result;
    result._Kind = DocKind_e::Bool;
    result._Bool = value;
    return result;
}

DocValue_t DocValue_t::Int(int64_t value)
{
    DocValue_t result;
    result._Kind = DocKind_e::Int;
    result._Int  = value;
    return result;
}

DocValue_t DocValue_t::Double(double value)
{
    DocValue_t result;
    result._Kind   = DocKind_e::Double;
    result._Double = value;
    return result;
}

DocValue_t DocValue_t::String(std::string value)
{
    DocValue_t result;
    result._Kind   = DocKind_e::String;
    result._String = std::move(value);
    return result;
}

DocValue_t DocValue_t::Array()
{
    return Array(std::vector<DocValue_t>());
}

DocValue_t DocValue_t::Array(std::vector<DocValue_t> items)
{
    DocValue_t result;
    result._Kind  = DocKind_e::Array;
    result._Items = std::move(items);
    return result;
}

DocValue_t DocValue_t::Object()
{
    return Object(std::vector<DocMember_t>());
}

DocValue_t DocValue_t::Object(std::vector<DocMember_t> members)
{
    DocValue_t result;
    result._Kind    = DocKind_e::Object;
    result._Members = std::move(members);
    return result;
}

double DocValue_t::GetDouble() const
{
    if (_Kind == DocKind_e::Double)
        return _Double;
    if (_Kind == DocKind_e::Int)
        return static_cast<double>(_Int);
    return 0.0;
}

const DocValue_t *DocValue_t::Find(std::string_view key) const
{
    for (const DocMember_t &member : _Members)
    {
        if (member.Key == key)
            return &member.Value;
    }
    return nullptr;
}

void DocValue_t::Append(DocValue_t item)
{
    if (_Kind == DocKind_e::Array)
        _Items.push_back(std::move(item));
}

void DocValue_t::Append(std::string key, DocValue_t value)
{
    if (_Kind == DocKind_e::Object)
        _Members.push_back(DocMember_t{std::move(key), std::move(value)});
}

std::optional<Value_t> DocValue_t::ToValue() const
{
    switch (_Kind)
    {
        case DocKind_e::Null: return Value_t();
        case DocKind_e::Bool: return Value_t(_Bool);
        case DocKind_e::Int: return Value_t(_Int);
        case DocKind_e::Double: return Value_t(_Double);
        case DocKind_e::String: return Value_t(_String);
        default: return std::nullopt;
    }
}

DocValue_t DocValue_t::FromValue(const Value_t &value)
{
    switch (value.Type())
    {
        case ValueType_e::Bool: return Bool(value.AsBool());
        case ValueType_e::Int: return Int(value.AsInt());
        case ValueType_e::Double: return Double(value.AsDouble());
        case ValueType_e::String: return String(std::string(value.AsStringView()));
        default: return DocValue_t();
    }
}

std::string DocValue_t::ToJson() const
{
    try
    {
        return Details::DumpJson(Details::ToJson(*this));
    }
    catch (...)
    {
        return "null";
    }
}

bool operator==(const DocValue_t &left, const DocValue_t &right)
{
    if (left._Kind != right._Kind)
        return false;

    switch (left._Kind)
    {
        case DocKind_e::Null: return true;
        case DocKind_e::Bool: return left._Bool == right._Bool;
        case DocKind_e::Int: return left._Int == right._Int;
        case DocKind_e::Double: return left._Double == right._Double;
        case DocKind_e::String: return left._String == right._String;
        case DocKind_e::Array: return left._Items == right._Items;
        case DocKind_e::Object:
        {
            if (left._Members.size() != right._Members.size())
                return false;
            for (size_t i = 0; i < left._Members.size(); ++i)
            {
                if (left._Members[i].Key != right._Members[i].Key || left._Members[i].Value != right._Members[i].Value)
                    return false;
            }
            return true;
        }
    }
    return false;
}

std::string AppendPointer(std::string_view pointer, std::string_view token)
{
    std::string result;
    result.reserve(pointer.size() + token.size() + 1);
    result.append(pointer);
    result.push_back('/');
    for (const char c : token)
    {
        if (c == '~')
            result.append("~0");
        else if (c == '/')
            result.append("~1");
        else
            result.push_back(c);
    }
    return result;
}

std::string AppendPointer(std::string_view pointer, size_t index)
{
    return AppendPointer(pointer, std::to_string(index));
}

// ----- JSON ------------------------------------------------------------------------------------------------------------------------------

namespace Details
{

Json_t ToJson(const DocValue_t &value)
{
    switch (value.Kind())
    {
        case DocKind_e::Null: return Json_t();
        case DocKind_e::Bool: return Json_t(value.GetBool());
        case DocKind_e::Int: return Json_t(value.GetInt());
        case DocKind_e::Double: return Json_t(value.GetDouble());
        case DocKind_e::String: return Json_t(value.GetString());
        case DocKind_e::Array:
        {
            Json_t array = Json_t::array();
            for (const DocValue_t &item : value.Items())
                array.push_back(ToJson(item));
            return array;
        }
        case DocKind_e::Object:
        {
            Json_t object = Json_t::object();
            for (const DocMember_t &member : value.Members())
                object[member.Key] = ToJson(member.Value);
            return object;
        }
    }
    return Json_t();
}

std::string DumpJson(const Json_t &json)
{
    return json.dump(-1, ' ', false, Json_t::error_handler_t::replace);
}

} // namespace Details

namespace
{

// Builds the DocValue_t directly from the SAX events of nlohmann-json: no intermediate nlohmann DOM, and the limits stop the reading as soon as they are
// exceeded (a deep or huge document is never built).
class DocumentBuilder_t
{
  public:
    using Json_type = nlohmann::json;

    explicit DocumentBuilder_t(const LoadLimits_t &limits)
        : _Limits(limits)
    {
    }

    bool null() { return _Add(DocValue_t()); }
    bool boolean(bool value) { return _Add(DocValue_t::Bool(value)); }
    bool number_integer(Json_type::number_integer_t value) { return _Add(DocValue_t::Int(value)); }
    bool number_unsigned(Json_type::number_unsigned_t value)
    {
        if (value > static_cast<uint64_t>((std::numeric_limits<int64_t>::max)()))
            return _Add(DocValue_t::Double(static_cast<double>(value)));
        return _Add(DocValue_t::Int(static_cast<int64_t>(value)));
    }
    bool number_float(Json_type::number_float_t value, const Json_type::string_t &) { return _Add(DocValue_t::Double(value)); }
    bool string(Json_type::string_t &value) { return _Add(DocValue_t::String(std::move(value))); }
    bool binary(Json_type::binary_t &) { return _Fail(LoadErrorKind_e::Syntax, "binary values are not supported"); }

    bool start_object(size_t) { return _Open(DocValue_t::Object()); }
    bool start_array(size_t) { return _Open(DocValue_t::Array()); }
    bool end_object() { return _Close(); }
    bool end_array() { return _Close(); }

    bool key(Json_type::string_t &key)
    {
        Frame_t &frame = _Stack.back();
        if (frame.Value->Find(key) != nullptr)
        {
            _Key    = key;
            _HasKey = true;
            return _Fail(LoadErrorKind_e::Syntax, "the key \"" + key + "\" is repeated");
        }
        _Key    = std::move(key);
        _HasKey = true;
        return true;
    }

    bool parse_error(size_t position, const std::string &, const nlohmann::detail::exception &exception)
    {
        if (!_Error.Message.empty())
            return false; // A limit or a repeated key stopped the parser: keep that error.

        _Error.Kind     = LoadErrorKind_e::Syntax;
        _Error.Pointer  = _CurrentPointer();
        _Error.Message  = exception.what();
        _Error.Position = position == 0 ? 0 : position - 1;
        return false;
    }

    bool Done() const { return _HasRoot && _Stack.empty() && _Error.Message.empty(); }
    DocValue_t TakeRoot() { return std::move(_Root); }
    LoadError_t TakeError() { return std::move(_Error); }

  private:
    struct Frame_t
    {
        DocValue_t *Value = nullptr;
        std::string Token; // Of this container in its parent.
    };

    std::string _CurrentPointer() const
    {
        std::string pointer;
        for (size_t i = 1; i < _Stack.size(); ++i)
            pointer = AppendPointer(pointer, _Stack[i].Token);
        if (!_Stack.empty())
        {
            const DocValue_t &container = *_Stack.back().Value;
            if (container.IsObject() && _HasKey)
                pointer = AppendPointer(pointer, _Key);
            else if (container.IsArray())
                pointer = AppendPointer(pointer, container.Items().size());
        }
        return pointer;
    }

    bool _Fail(LoadErrorKind_e kind, std::string message)
    {
        if (_Error.Message.empty())
        {
            _Error.Kind    = kind;
            _Error.Pointer = _CurrentPointer();
            _Error.Message = std::move(message);
        }
        return false;
    }

    bool _Count()
    {
        if (++_Nodes > _Limits.MaxNodes)
            return _Fail(LoadErrorKind_e::Limit, "the document has more than " + std::to_string(_Limits.MaxNodes) + " values");
        return true;
    }

    // Inserts `value` in the current container (or as the root) and returns where it is stored.
    DocValue_t *_Insert(DocValue_t value, std::string &token)
    {
        if (_Stack.empty())
        {
            _Root    = std::move(value);
            _HasRoot = true;
            return &_Root;
        }

        DocValue_t &container = *_Stack.back().Value;
        if (container.IsArray())
        {
            token = std::to_string(container.Items().size());
            container.Append(std::move(value));
            return const_cast<DocValue_t *>(&container.Items().back());
        }

        token = _Key;
        container.Append(std::move(_Key), std::move(value));
        _Key.clear();
        _HasKey = false;
        return const_cast<DocValue_t *>(&container.Members().back().Value);
    }

    bool _Add(DocValue_t value)
    {
        if (!_Count())
            return false;
        std::string token;
        _Insert(std::move(value), token);
        return true;
    }

    bool _Open(DocValue_t container)
    {
        if (!_Count())
            return false;
        if (_Stack.size() >= _Limits.MaxDepth)
            return _Fail(LoadErrorKind_e::Limit, "the document is nested deeper than " + std::to_string(_Limits.MaxDepth) + " levels");

        std::string token;
        DocValue_t *stored = _Insert(std::move(container), token);
        _Stack.push_back(Frame_t{stored, std::move(token)});
        return true;
    }

    bool _Close()
    {
        _Stack.pop_back();
        return true;
    }

    const LoadLimits_t &_Limits;
    DocValue_t _Root;
    bool _HasRoot = false;
    std::vector<Frame_t> _Stack; // The containers being filled. A child is only appended to the last one, so the pointers stay valid.
    std::string _Key;
    bool _HasKey  = false;
    size_t _Nodes = 0;
    LoadError_t _Error;
};

} // namespace

DocumentResult_t ParseJsonDocument(std::string_view text, const LoadLimits_t &limits)
{
    DocumentResult_t result;

    if (text.size() > limits.MaxDocumentBytes)
    {
        result.Error.Kind    = LoadErrorKind_e::Limit;
        result.Error.Message = "the document is " + std::to_string(text.size()) + " bytes long, more than the limit of " + std::to_string(limits.MaxDocumentBytes);
        return result;
    }

    try
    {
        DocumentBuilder_t builder(limits);
        nlohmann::json::sax_parse(text.begin(), text.end(), &builder, nlohmann::json::input_format_t::json, true, false);
        if (builder.Done())
        {
            result.Ok       = true;
            result.Document = builder.TakeRoot();
            return result;
        }

        result.Error = builder.TakeError();
        if (result.Error.Message.empty())
            result.Error.Message = "the document is incomplete";
    }
    catch (const std::exception &e)
    {
        result.Error.Kind    = LoadErrorKind_e::Syntax;
        result.Error.Message = e.what();
    }
    catch (...)
    {
        result.Error.Kind    = LoadErrorKind_e::Syntax;
        result.Error.Message = "unknown exception";
    }
    return result;
}

} // namespace OverlayUi
