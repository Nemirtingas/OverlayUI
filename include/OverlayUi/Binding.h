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

#include <OverlayUi/Converter.h>
#include <OverlayUi/Path.h>
#include <OverlayUi/Value.h>
#include <OverlayUi/ViewModel.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

// Bindings
// --------
// A property of a control is either a literal (`"Text": "Hello"`) or a binding to a value of the data (`"Text": "{Binding Title}"`). Bound_t<T> is the
// member of a control that holds either: `Get(context)` gives the value (read again on every call: there is no change notification), `Set(context, value)`
// writes it back for a TwoWay binding.
//
// The two syntaxes
// ----------------
// Short form, a string:      "{Binding Items[3].Title, Mode=TwoWay, Source=Root, Converter=Format, ConverterParameter='{0} pts', Fallback='?'}"
// Object form, a JSON object: { "Binding": "Items[3].Title", "Mode": "TwoWay", "Source": "Root", "Converter": "Format", "ConverterParameter": "{0} pts",
//                               "Fallback": "?" }
// Both end in the same BindingSpec_t, so they give the same binding.
//
//  - Binding (positional first item, or `Path=`): a path (Path.h). Absent or empty: the data context itself.
//  - Mode: OneWay (default: read on every Get), TwoWay (also written back by Set), OneTime (read once, see below).
//  - Source: where the path starts. `Self` (default): the data context of the control. `Parent`: the data context that was in effect before the nearest
//    replacement of the data context above the control (see BindingContext_t). `Root`: the data context of the view. `ViewModel=Name`: a ViewModel
//    registered by name (ViewModelRegistry_t); in the short form `ViewModel=Name` is also a key of its own (`{Binding Title, ViewModel=Settings}`).
//  - Converter: the name of a converter (Converter.h); ConverterParameter: its literal parameter.
//  - Fallback: the literal returned when the source cannot be read (below); without it, the default value of the type (false, 0, "", an empty image,
//    a null Value_t).
//
// Short form syntax: `{Binding` then optionally a path, then `Key=value` items, separated by commas, then `}`. Spaces and tabs around the items, the keys
// and the values are ignored (the path itself contains none, Path.h). A value is either bare (up to the next comma or `}`; may contain `=`, not braces)
// or quoted with `'` or `"` (backslash escapes the quote and the backslash: `\'`, `\"`, `\\`). A bare ConverterParameter or Fallback is typed: `true` and
// `false` are bools, `12` an integer, `1.5` a floating point number, anything else a string; a quoted one is always a string (the control converts it to
// its type: Value_t's strict rules). Keys are case sensitive and given once. Nothing may follow the closing brace.
//
// Translated text: `{Tr Key, Path0, Path1, Plurals=Path}` (Localization.h) is the text of `Key` in the language of the host (Source Text). `Key` is a
// translation key (identifiers joined by dots). The paths that follow it, all optional, are read from the data context of the control (like Source
// Self): they are the parameters `{0}`, `{1}`... of the text (at most 10). `Plurals=Path`, at most once, is the value that chooses the variant of a text
// with variants; without it the text is its "Other" variant. Nothing else is accepted (no Mode, Converter or Fallback): `{Tr Inventory.Title}`,
// `{Tr Inventory.Moved, Item.Name, Target}`, `{Tr Inventory.ItemCount, Count, Plurals=Count}`. The binding needs the localization of the converter
// registry (ConverterRegistry_t::Localization), which UiHost_t gives.
//
// A string that starts with `{{` is not a binding: the first brace is an escape and the literal is the text without it ("{{Binding X}" is the
// literal "{Binding X}"). Any other string that starts with `{` must be a well formed binding: `{Bnding X}` is an error, not a literal. A string that
// does not start with `{` (even " {Binding X}" or "Hello {Binding X}") is a literal.
//
// Errors have a position (byte offset in the text) and a message; nothing is thrown.
//
// What the loader of the views does with its JSON
// ----------------------------------------------------------
// The library does not see nlohmann-json. The loader reads the JSON node of a property and calls, depending on what it finds:
//  - a string:            Bound_t<T>::FromString(text, &converters)        (literal or short form)
//  - another scalar:      Bound_t<T>::FromLiteral(Value_t(...))           (a JSON boolean, integer, number)
//  - an object:           it fills a BindingSpec_t with ApplyBindingKey(spec, key, value, error) for each member (keys "Binding", "Mode", "Source",
//                         "Converter", "ConverterParameter", "Fallback"; IsBindingKey(key) tells an unknown member to report at its JSON pointer; a
//                         value is a Value_t made from the JSON value: String, Int, Double, Bool, Null), sets `spec.Origin` to the JSON pointer, then
//                         calls Bound_t<T>::FromSpec(spec, &converters).
// Each returns a result with `Ok`, the Bound_t and a BindingError_t (message and position, relative to the string or to the value of the key). The loader
// prefixes the JSON pointer. The loader owns the ConverterRegistry_t lookup: a Converter that is not registered is a loading error (Create).
//
// Reading
// -------
// `Get` resolves the path from the source, runs the converter and converts the result to T with the strict rules of Value_t (an Int reads as a Bool, the
// string "12" as an Int, "abc" does not). Outcomes (BoundStatus_e):
//  - Ok:       the value was read.
//  - Unset:    nothing to read, and this is not an error: the source or a ViewModel in the middle of the path is null (nothing selected, NullValue), or the
//              value reached is null. The fallback (or the default) is returned. Never reported.
//  - Failed:   an error. The fallback (or the default) is returned and the error is reported once (below).
// A converter is not called for a null value (Unset).
//
// An error is: the source is unavailable (no Parent or Root context, a ViewModel that is not registered or was destroyed, no registry), the path fails
// (unknown member, index out of range, not an object, the code of the host threw), the value does not convert to T, or the converter rejected it or threw.
//
// Reporting once
// --------------
// An error is reported with ReportUiError() (the exceptions of converters included) when it appears, then never again while the same error stays: the key is
// the kind of error, the type of the failure and the segment of the path, not the text. A different error is reported. After a successful read (Ok or
// Unset) the binding is "recovered": if it fails again, even with the same error, it is reported again. Reading and writing are tracked separately (a
// binding that reads fine can fail to write). The message names the origin (`BindingSpec_t::Origin`), the binding in short form and the cause. A getter of
// the host that throws is reported once by the ViewModel (until it succeeds again), and once by the binding.
//
// OneTime
// -------
// Read until the first successful read (Ok), then the value (after the converter) is kept and never read again. While the read does not succeed (the
// ViewModel is not registered yet, nothing is selected) it behaves like OneWay and returns the fallback. A value that is borrowed (a list, a ViewModel
// or a command of a Bound_t<Value_t>) cannot be kept beyond the frame: it is read again on every Get.
//
// Writing
// -------
// `Set` applies to a TwoWay binding only: the value goes through the inverse of the converter, then Path_t::Set writes it to the ViewModel that owns the
// last member of the path. Any other mode returns NotTwoWay without writing (and without error: a OneWay checkbox simply shows the source again on the
// next frame). The errors (read-only property, type mismatch, unknown member, the path does not end with a member, inverse rejected or thrown) are
// reported once. A null ViewModel in the path is Unset: nothing written, nothing reported. A TwoWay binding with a converter needs a converter with an
// inverse: otherwise it is refused when it is created.
//
// Threads
// -------
// Get and Set (and Binding_t::Read/Write) run in the UI queue only (asserted in Debug). Parsing and creating a binding may run anywhere, except that
// the lookup of a converter in the ConverterRegistry_t is UI queue only. Get does not allocate in the common case (OneWay, bool, number, short string,
// Value_t; no converter that builds strings), and a binding that keeps failing with the same error does not allocate either: only the first report does.
// A String longer than the small string buffer is copied (a Value_t owns its string).

namespace OverlayUi
{

enum class BindingMode_e
{
    OneWay,
    TwoWay,
    OneTime,
};

enum class BindingSource_e
{
    Self,
    Parent,
    Root,
    ViewModel,
    Text, // The translated text BindingSpec_t::Text: the `{Tr Key}` form (Localization.h). Not a value of the Source key.
};

// "OneWay", "TwoWay", "OneTime" / "Self", "Parent", "Root", "ViewModel", "Text". Never null.
const char *ToString(BindingMode_e mode) noexcept;
const char *ToString(BindingSource_e source) noexcept;

// The data a binding is evaluated against: what `Self`, `Parent` and `Root` designate, and the registry of the ViewModels that `ViewModel=Name` looks up.
// All the values are borrowed (Value_t): valid for the frame that built the context. A context is cheap to copy; the controls build one per frame
// (or per child) and pass it down.
//
//  - Root:   the data context given to the view by the host (a ViewModel, usually).
//  - Self:   the data context of the control. It starts as the Root and is replaced by the `DataContext` property of a control and by the element of a
//            list for each instance of an `ItemTemplate` (WithSelf).
//  - Parent: the data context that Self replaced. A control that does not replace the data context inherits the context of its parent unchanged, so Parent
//            stays the same down a chain of such controls. Parent is only one level: the Parent of a Parent is not reachable (use Root or ViewModel=Name).
//            Null for the view itself, before any replacement: a binding with `Source=Parent` there is an error ("no parent data context").
struct BindingContext_t
{
    Value_t Self;
    Value_t Parent;
    Value_t Root;
    const ViewModelRegistry_t *Registry = nullptr; // Null: `ViewModel=Name` sources are unavailable.

    BindingContext_t() = default;

    // The context of a view: Self and Root are `root`, Parent is null.
    explicit BindingContext_t(Value_t root, const ViewModelRegistry_t *registry = nullptr)
        : Self(root)
        , Root(std::move(root))
        , Registry(registry)
    {
    }

    // The context of a child that replaces the data context: Self is `self`, Parent is the Self of this context, Root and the registry are kept.
    BindingContext_t WithSelf(Value_t self) const
    {
        BindingContext_t context = *this;
        context.Parent           = Self;
        context.Self             = std::move(self);
        return context;
    }
};

// What went wrong when parsing or creating a binding.
struct BindingError_t
{
    std::string Message;
    // Byte offset in the text that was parsed (ParseBindingString), or in the value of the key (ApplyBindingKey: in the path for "Binding"; 0 for the
    // other keys). 0 when there is no position (Create).
    size_t Position = 0;
};

// The parsed form of a binding, before it is bound to converters. The same for both syntaxes.
struct BindingSpec_t
{
    Path_t Path; // The empty path: the source itself.
    BindingMode_e Mode     = BindingMode_e::OneWay;
    BindingSource_e Source = BindingSource_e::Self;
    std::string ViewModel;           // The name for Source == ViewModel, empty otherwise.
    std::string Text;                // The key for Source == Text, empty otherwise.
    std::vector<Path_t> Parameters;  // Source == Text: the paths of the parameters `{0}`, `{1}`..., from the data context.
    std::optional<Path_t> Plurals;   // Source == Text: the path of the value that chooses the variant.
    std::string Converter;           // Empty: none.
    Value_t ConverterParameter;      // Null: none.
    std::optional<Value_t> Fallback; // Empty: the default value of the type.
    std::string Origin;              // Where the binding was written, for messages (the JSON pointer): not part of the comparison.

    // The same binding: path, mode, source, ViewModel, converter, parameter and fallback (Value_t equality: no conversion between types).
    friend bool operator==(const BindingSpec_t &left, const BindingSpec_t &right);
    friend bool operator!=(const BindingSpec_t &left, const BindingSpec_t &right) { return !(left == right); }
};

// True for the keys that ApplyBindingKey knows: "Binding", "Path" (same thing), "Mode", "Source", "ViewModel", "Converter", "ConverterParameter",
// "Fallback".
bool IsBindingKey(std::string_view key);

// Sets one key of a binding from a value, with the same rules for both syntaxes (the short form parser calls it for each item, the loader for each
// member of the JSON object). Returns false and fills `error` when the key is unknown or the value is not valid for it:
//  - Binding / Path: a String, a path (Path_t::Parse: no space; `error.Position` is the byte offset in the string).
//  - Mode:           a String: "OneWay", "TwoWay" or "OneTime" (case sensitive).
//  - Source:         a String: "Self", "Parent", "Root" or "ViewModel=Name" (`Name` an identifier, see ViewModel.h).
//  - ViewModel:      a String, the name of a registered ViewModel; sets Source to ViewModel.
//  - Converter:      a String, an identifier. Whether it exists is checked by Binding_t::Create.
//  - ConverterParameter, Fallback: any value but a list, ViewModel or command. A null Fallback clears it.
// The Source and ViewModel keys replace each other.
bool ApplyBindingKey(BindingSpec_t &spec, std::string_view key, const Value_t &value, BindingError_t &error);

enum class BindingTextKind_e
{
    Literal, // Not a binding: `Literal` holds the text (without the escaping brace).
    Binding, // A binding in the short form: `Spec`.
    Error,   // A string that starts with `{` and is not a well formed binding: `Error`.
};

struct BindingTextResult_t
{
    BindingTextKind_e Kind = BindingTextKind_e::Literal;
    std::string Literal;
    BindingSpec_t Spec;
    BindingError_t Error;

    bool IsBinding() const { return Kind == BindingTextKind_e::Binding; }
    bool Ok() const { return Kind != BindingTextKind_e::Error; }
};

// Analyzes a string value of a property: a literal, an escaped literal (`{{`) or a binding in the short form. See the syntax above.
BindingTextResult_t ParseBindingString(std::string_view text);

namespace Details
{

// What a Bound_t can hold: what a property can (bool, integers, floating point numbers, std::string, ImageRef_t), or a Value_t for anything (the list of
// an ItemsControl, a command, a DataContext, a value whose type is only known when read).
template <typename T>
inline constexpr bool IsBoundType_v = IsPropertyVariable_v<T> || std::is_same_v<T, Value_t>;

template <typename T>
constexpr const char *BoundTypeName()
{
    if constexpr (std::is_same_v<T, Value_t>)
        return "Value";
    else if constexpr (std::is_same_v<T, bool>)
        return "Bool";
    else if constexpr (std::is_integral_v<T>)
        return "Int";
    else if constexpr (std::is_floating_point_v<T>)
        return "Double";
    else if constexpr (std::is_same_v<T, ImageRef_t>)
        return "Image";
    else
        return "String";
}

// A List, a ViewModel or a command: a pointer that only lives for the frame, so a value that cannot be kept.
inline bool IsBorrowed(const Value_t &value)
{
    const ValueType_e type = value.Type();
    return type == ValueType_e::List || type == ValueType_e::ViewModel || type == ValueType_e::Command;
}

// What went wrong the last time, to report an error once. Small and comparable: no text.
struct BindingErrorKey_t
{
    uint8_t Kind    = 0; // 0: no error.
    uint8_t Code    = 0;
    uint32_t Detail = 0;

    bool IsSet() const { return Kind != 0; }
    friend bool operator==(const BindingErrorKey_t &left, const BindingErrorKey_t &right)
    {
        return left.Kind == right.Kind && left.Code == right.Code && left.Detail == right.Detail;
    }
    friend bool operator!=(const BindingErrorKey_t &left, const BindingErrorKey_t &right) { return !(left == right); }
};

// The state of one use of a binding (one Bound_t): what it reported last, for reading and for writing. A copy of a Bound_t copies it.
struct BindingState_t
{
    BindingErrorKey_t Read;
    BindingErrorKey_t Write;
};

} // namespace Details

enum class BindingReadStatus_e
{
    Ok,     // `Value` is the value read (and converted).
    Unset,  // Nothing to read, not an error (a null source, ViewModel in the path or value).
    Failed, // An error, reported once.
};

struct BindingRead_t
{
    BindingReadStatus_e Status = BindingReadStatus_e::Unset;
    Value_t Value; // Not null when Status is Ok. Borrowed values follow the rules of Value_t.
};

enum class BoundStatus_e
{
    Literal, // The Bound_t holds a literal.
    Ok,
    Unset,
    Failed,
};

enum class BoundSetStatus_e
{
    Ok,        // Written.
    NotBound,  // The Bound_t holds a literal: there is nothing to write.
    NotTwoWay, // The binding is OneWay or OneTime: nothing written, nothing reported.
    Unset,     // A null ViewModel in the path (or a null source): nothing written, nothing reported.
    Failed,    // An error, reported once: the source is unavailable, the property is read-only or of another type, the inverse converter failed...
};

// "Literal", "Ok", "Unset", "Failed" / "Ok", "NotBound", "NotTwoWay", "Unset", "Failed". Never null.
const char *ToString(BoundStatus_e status) noexcept;
const char *ToString(BoundSetStatus_e status) noexcept;

struct BindingCreateResult_t;

// A binding, ready to use: the parsed path, mode, source, the converter (kept alive) and the fallback. Immutable and shareable (`std::shared_ptr<const
// Binding_t>`: a template can give the same one to all the instances of a control). What changes per use (the errors already reported, the OneTime value)
// is in the Bound_t that uses it. Bound_t<T> is the interface for the controls; Read and Write are what it calls.
class Binding_t
{
  public:
    // Checks the spec and looks the converter up (`converters` may be null when the spec names none): an unknown converter, a TwoWay binding with a
    // converter that has no inverse, a Source of ViewModel without a valid name (or a name without that Source) are errors.
    static BindingCreateResult_t Create(const BindingSpec_t &spec, const ConverterRegistry_t *converters);

    const BindingSpec_t &Spec() const { return _Spec; }
    const Path_t &Path() const { return _Spec.Path; }
    BindingMode_e Mode() const { return _Spec.Mode; }
    BindingSource_e Source() const { return _Spec.Source; }
    const std::shared_ptr<const Converter_t> &Converter() const { return _Converter; }

    // The binding in the short form, as ParseBindingString reads it back to the same spec: `{Binding Items[3].Title, Mode=TwoWay, Converter=Not}`.
    // Allocates: for messages and tools, not for every frame.
    std::string Describe() const;

    // Resolves the source and the path and runs the converter. Reports an error once (the key is kept in `state`). Does not clear the error of `state`
    // when the status is Ok: the caller does after it converted the value (ConfirmRead), or reports a type mismatch (RejectRead). Unset clears it.
    BindingRead_t Read(const BindingContext_t &context, Details::BindingState_t &state) const;
    void ConfirmRead(Details::BindingState_t &state) const { state.Read = {}; }
    // The value read cannot be converted to the type the control wants (`targetType`, a name for the message): reported once.
    void RejectRead(Details::BindingState_t &state, const Value_t &value, const char *targetType) const;

    // Writes `value` (TwoWay only). Reports an error once; clears it when the write succeeds.
    BoundSetStatus_e Write(const BindingContext_t &context, const Value_t &value, Details::BindingState_t &state) const;

  private:
    Binding_t() = default;

    // Gives the root of the path: a value of `context`, or `holder` for a registered ViewModel, which `keepAlive` holds for the duration of the call.
    // Returns false, and the key of the error, when the source is unavailable.
    bool _ResolveSource(const BindingContext_t &context, const Value_t *&root, Value_t &holder, std::shared_ptr<ViewModel_t> &keepAlive, Details::BindingErrorKey_t &error) const;
    std::string _SourceMessage(const Details::BindingErrorKey_t &key) const;
    // Source Text: resolves the parameters and asks the localization.
    BindingRead_t _ReadText(const BindingContext_t &context, Details::BindingState_t &state) const;
    // Delivers "<origin>: <binding in short form>: <cause>" to ReportUiError().
    void _Emit(const std::string &cause) const;

    BindingSpec_t _Spec;
    std::shared_ptr<const Converter_t> _Converter;
    std::shared_ptr<const Localization_t> _Localization; // Source Text only.
};

struct BindingCreateResult_t
{
    bool Ok = false;
    std::shared_ptr<const Binding_t> Binding;
    BindingError_t Error;
};

template <typename T>
struct BoundResult_t;

// A value of type T that is a literal or a binding. T is bool, an integer type, float or double, std::string, ImageRef_t, or Value_t (anything: a list, a
// command, a DataContext).
//
// A default constructed Bound_t is the literal T{}. Copying gives an independent binding (it shares the immutable Binding_t, copies what was reported and
// the OneTime value). Get and Set are const: what they update is bookkeeping (what was reported, the OneTime value), not the value. UI queue only.
template <typename T>
class Bound_t
{
    static_assert(Details::IsBoundType_v<T>, "OverlayUi::Bound_t<T>: T must be bool, an integer, a floating point number, std::string, ImageRef_t or Value_t");

  public:
    // The literal T{}.
    Bound_t() = default;

    // A literal (implicit: `Bound_t<bool> Visible = true;`).
    Bound_t(T literal)
        : _Literal(std::move(literal))
    {
    }

    // ----- Creation (the loader) -----------------------------------------------------------------------------------------------------
    // Each returns `Ok` with the Bound_t, or an error with a message and a position. Nothing is thrown.

    // A string property: a literal (converted to T with the strict rules: "12" for an Int, "abc" is an error for an Int), an escaped literal or a
    // binding in the short form (ParseBindingString). `converters` may be null when no converter is named.
    static BoundResult_t<T> FromString(std::string_view text, const ConverterRegistry_t *converters);

    // A literal that is not text (a JSON boolean or number) or text that must not be analyzed. An error when it cannot be converted to T.
    static BoundResult_t<T> FromLiteral(const Value_t &literal);

    // A binding in the object form, filled with ApplyBindingKey.
    static BoundResult_t<T> FromSpec(const BindingSpec_t &spec, const ConverterRegistry_t *converters);

    // A binding made before (shared): checks that its fallback converts to T.
    static BoundResult_t<T> FromBinding(std::shared_ptr<const Binding_t> binding);

    // ----- Inspection -----------------------------------------------------------------------------------------------------------------
    bool IsBound() const { return _Binding != nullptr; }
    const Binding_t *Binding() const { return _Binding.get(); }
    const T &Literal() const { return _Literal; }

    // The outcome of the last Get (Literal before the first one for a literal).
    BoundStatus_e LastStatus() const { return _LastStatus; }

    // ----- Use (UI queue) ---------------------------------------------------------------------------------------------------------------

    // The value: the literal, or what the binding reads; on Unset and Failed the fallback or T{}. See "Reading" above.
    T Get(const BindingContext_t &context) const
    {
        if (_Binding == nullptr)
        {
            _LastStatus = BoundStatus_e::Literal;
            return _Literal;
        }

        if (_Cache)
        {
            _LastStatus = BoundStatus_e::Ok;
            return *_Cache;
        }

        BindingRead_t read = _Binding->Read(context, _State);
        if (read.Status == BindingReadStatus_e::Ok)
        {
            std::optional<T> converted = Details::ConvertFromValue<T>(read.Value);
            if (converted)
            {
                _Binding->ConfirmRead(_State);
                _LastStatus = BoundStatus_e::Ok;
                if (_Binding->Mode() == BindingMode_e::OneTime && !Details::IsBorrowed(read.Value))
                    _Cache = *converted;
                return std::move(*converted);
            }

            _Binding->RejectRead(_State, read.Value, Details::BoundTypeName<T>());
            read.Status = BindingReadStatus_e::Failed;
        }

        _LastStatus = read.Status == BindingReadStatus_e::Unset ? BoundStatus_e::Unset : BoundStatus_e::Failed;
        return _Fallback ? *_Fallback : T{};
    }

    // Writes `value` back for a TwoWay binding. See "Writing" above.
    BoundSetStatus_e Set(const BindingContext_t &context, const T &value) const
    {
        if (_Binding == nullptr)
            return BoundSetStatus_e::NotBound;

        return _Binding->Write(context, Value_t(value), _State);
    }

  private:
    template <typename U>
    friend struct BoundResult_t;

    T _Literal{};
    std::shared_ptr<const Binding_t> _Binding;
    std::optional<T> _Fallback; // The Fallback of the binding, converted to T once.

    mutable Details::BindingState_t _State;
    mutable std::optional<T> _Cache; // OneTime: the value after the first successful read.
    mutable BoundStatus_e _LastStatus = BoundStatus_e::Literal;
};

template <typename T>
struct BoundResult_t
{
    bool Ok = false;
    Bound_t<T> Bound;
    BindingError_t Error;
};

// ----- Bound_t creation -----------------------------------------------------------------------------------------------------------------

template <typename T>
BoundResult_t<T> Bound_t<T>::FromLiteral(const Value_t &literal)
{
    BoundResult_t<T> result;

    if (Details::IsBorrowed(literal))
    {
        result.Error.Message = std::string("a literal cannot be a ") + ToString(literal.Type());
        return result;
    }

    std::optional<T> converted = Details::ConvertFromValue<T>(literal);
    if (!converted)
    {
        result.Error.Message = std::string("the literal ") + ToString(literal.Type()) + " cannot be converted to " + Details::BoundTypeName<T>();
        return result;
    }

    result.Ok             = true;
    result.Bound._Literal = std::move(*converted);
    return result;
}

template <typename T>
BoundResult_t<T> Bound_t<T>::FromBinding(std::shared_ptr<const Binding_t> binding)
{
    BoundResult_t<T> result;

    if (binding == nullptr)
    {
        result.Error.Message = "no binding";
        return result;
    }

    if (binding->Spec().Fallback)
    {
        std::optional<T> fallback = Details::ConvertFromValue<T>(*binding->Spec().Fallback);
        if (!fallback)
        {
            result.Error.Message = std::string("the Fallback (") + ToString(binding->Spec().Fallback->Type()) + ") cannot be converted to " + Details::BoundTypeName<T>();
            return result;
        }
        result.Bound._Fallback = std::move(fallback);
    }

    result.Ok             = true;
    result.Bound._Binding = std::move(binding);
    return result;
}

template <typename T>
BoundResult_t<T> Bound_t<T>::FromSpec(const BindingSpec_t &spec, const ConverterRegistry_t *converters)
{
    BindingCreateResult_t created = Binding_t::Create(spec, converters);
    if (!created.Ok)
    {
        BoundResult_t<T> result;
        result.Error = std::move(created.Error);
        return result;
    }
    return FromBinding(std::move(created.Binding));
}

template <typename T>
BoundResult_t<T> Bound_t<T>::FromString(std::string_view text, const ConverterRegistry_t *converters)
{
    BindingTextResult_t parsed = ParseBindingString(text);
    switch (parsed.Kind)
    {
        case BindingTextKind_e::Binding: return FromSpec(parsed.Spec, converters);

        case BindingTextKind_e::Literal: return FromLiteral(Value_t(std::move(parsed.Literal)));

        case BindingTextKind_e::Error: break;
    }

    BoundResult_t<T> result;
    result.Error = std::move(parsed.Error);
    return result;
}

} // namespace OverlayUi
