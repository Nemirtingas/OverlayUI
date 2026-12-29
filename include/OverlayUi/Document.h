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
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The description of a view, independent of its syntax
// ----------------------------------------------------
// A view is written in JSON today (and maybe in XML later). The syntax is only a front end: it produces a DocValue_t, a small tree of null, booleans,
// numbers, strings, arrays and objects whose members keep their order. Everything after it (the property tables of the controls, the loader, the
// controls) only sees DocValue_t, never nlohmann-json, so another syntax only has to produce the same tree:
//
//  - a control is an object with a "Type" member (the type name) and one member per property;
//  - a property value is a scalar, an array (a size: [480, 640]; a list of flags), a binding (a string "{Binding ...}" or an object with a "Binding"
//    member), a control (Content), an array of controls (Children) or a control description to instantiate several times (ItemTemplate).
//
// The locations given in the errors are JSON pointers (RFC 6901) built from the member names and the array indices: "/Content/Children/2/Text". They
// describe the position in the tree, so they keep their meaning for another syntax that produces the same tree.
//
// Threads: a DocValue_t is a plain value, and ParseJsonDocument may run on any thread (the views can be read and parsed outside of the UI queue).

namespace OverlayUi
{

enum class DocKind_e
{
    Null,
    Bool,
    Int,
    Double,
    String,
    Array,
    Object,
};

// "Null", "Bool", "Int", "Double", "String", "Array", "Object". Never null.
const char *ToString(DocKind_e kind) noexcept;

struct DocMember_t;

class DocValue_t
{
  public:
    // Null.
    DocValue_t() = default;

    static DocValue_t Bool(bool value);
    static DocValue_t Int(int64_t value);
    static DocValue_t Double(double value);
    static DocValue_t String(std::string value);
    // An empty array / object. Overloads, not default arguments: a default `= {}` builds and destroys a std::vector<DocMember_t> where
    // DocMember_t is still incomplete, which libc++ refuses since C++20 (constexpr std::vector).
    static DocValue_t Array();
    static DocValue_t Array(std::vector<DocValue_t> items);
    static DocValue_t Object();
    static DocValue_t Object(std::vector<DocMember_t> members);

    DocKind_e Kind() const { return _Kind; }
    bool IsNull() const { return _Kind == DocKind_e::Null; }
    bool IsString() const { return _Kind == DocKind_e::String; }
    bool IsArray() const { return _Kind == DocKind_e::Array; }
    bool IsObject() const { return _Kind == DocKind_e::Object; }
    bool IsNumber() const { return _Kind == DocKind_e::Int || _Kind == DocKind_e::Double; }

    // The scalar; the default for another kind (false, 0, 0.0, "").
    bool GetBool() const { return _Kind == DocKind_e::Bool && _Bool; }
    int64_t GetInt() const { return _Kind == DocKind_e::Int ? _Int : 0; }
    // An Int converts.
    double GetDouble() const;
    const std::string &GetString() const { return _String; }

    // Empty for another kind.
    const std::vector<DocValue_t> &Items() const { return _Items; }
    const std::vector<DocMember_t> &Members() const { return _Members; }

    // The member named `key` of an object (the first one), or null.
    const DocValue_t *Find(std::string_view key) const;

    // Appends to an array / an object (no check of duplicate keys). No effect on another kind.
    void Append(DocValue_t item);
    void Append(std::string key, DocValue_t value);

    // A scalar as a Value_t (Null, Bool, Int, Double, String); empty for an array or an object.
    std::optional<Value_t> ToValue() const;

    // A scalar Value_t as a DocValue_t; Null for a list, a ViewModel, a command or an image.
    static DocValue_t FromValue(const Value_t &value);

    // Compact JSON (UTF-8; invalid UTF-8 replaced). For messages and tools.
    std::string ToJson() const;

    friend bool operator==(const DocValue_t &left, const DocValue_t &right);
    friend bool operator!=(const DocValue_t &left, const DocValue_t &right) { return !(left == right); }

  private:
    DocKind_e _Kind = DocKind_e::Null;
    bool _Bool      = false;
    int64_t _Int    = 0;
    double _Double  = 0.0;
    std::string _String;
    std::vector<DocValue_t> _Items;
    std::vector<DocMember_t> _Members;
};

struct DocMember_t
{
    std::string Key;
    DocValue_t Value;
};

// Appends a reference token to a JSON pointer: `pointer + "/" + token`, with "~" and "/" escaped as "~0" and "~1".
std::string AppendPointer(std::string_view pointer, std::string_view token);
std::string AppendPointer(std::string_view pointer, size_t index);

// ----- Errors ---------------------------------------------------------------------------------------------------------------------------

enum class LoadErrorKind_e
{
    Syntax,          // The text is not valid JSON (Position is the byte offset), or an object repeats a key.
    Limit,           // A limit of LoadLimits_t is exceeded: document size, depth or number of values.
    UnknownType,     // "Type" names a control that is not registered.
    UnknownProperty, // A member that the control does not declare.
    InvalidValue,    // A value of the wrong kind or out of range for its property ("Size": "big"); a control that is not an object.
    NotBindable,     // A binding given to a property that only takes a literal ("Name": "{Binding X}").
    MissingProperty, // A required property is absent, or the "Type" of a control.
    InvalidBinding,  // A malformed binding ("{Bnding X}", "Mode": "Sometimes"), an unknown converter.
    DuplicateName,   // Two controls of the same name scope have the same Name.
    Failed,          // The code of the host threw while the controls were created (a constructor). The exception was reported.
};

// "Syntax", "Limit", ... Never null.
const char *ToString(LoadErrorKind_e kind) noexcept;

struct LoadError_t
{
    LoadErrorKind_e Kind = LoadErrorKind_e::Syntax;
    std::string Pointer; // JSON pointer of the value at fault ("" is the whole document).
    std::string Message;
    size_t Position = 0; // Syntax: the byte offset in the text. Otherwise 0.

    // "<pointer>: <message>", or "(document): <message>" for the empty pointer.
    std::string ToString() const;
};

// Limits applied when a document is read. A document beyond them is refused (LoadErrorKind_e::Limit).
struct LoadLimits_t
{
    size_t MaxDocumentBytes = 1024 * 1024; // Size of the text.
    size_t MaxDepth         = 64;          // Nesting of arrays and objects; also of controls (a control in a control in ...).
    size_t MaxNodes         = 20000;       // Values in the document (every scalar, array and object counts one).
};

struct DocumentResult_t
{
    bool Ok = false;
    DocValue_t Document; // Null when not Ok.
    LoadError_t Error;
};

// Reads a JSON text into a DocValue_t. Stops at the first error: a syntax error, a key repeated in an object, a limit. Any thread; never throws.
// A number that is an integer in the text and fits in an int64_t is an Int; any other number is a Double.
DocumentResult_t ParseJsonDocument(std::string_view text, const LoadLimits_t &limits = {});

} // namespace OverlayUi
