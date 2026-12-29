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

#include <OverlayUi/ImGui.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

// Value_t is the currency of the UI: what a property returns, what a binding reads and writes, what a command receives.
//
// Ownership
// ---------
// Null, bool, integer, floating point number, string and image are values: a Value_t owns them (a string is copied).
// List, ViewModel and command are *borrowed*: a Value_t holds a pointer and does not keep the object alive. Such a value is only valid for the
// task or the frame that produced it, and as long as its owner (the ViewModel that declared it) lives. Never store it for a later frame; read it again.
//
// Threads
// -------
// A Value_t is a plain value: it can be copied and moved to any thread, except that a borrowed pointer it holds may only be used in the UI queue.

namespace OverlayUi
{

class Command_t;
class IList_t;
class ViewModel_t;

// The order is the order of the alternatives of Value_t; do not reorder.
enum class ValueType_e
{
    Null,
    Bool,
    Int,
    Double,
    String,
    Image,
    List,
    ViewModel,
    Command,
};

// "Null", "Bool", "Int", "Double", "String", "Image", "List", "ViewModel", "Command". Never null.
const char *ToString(ValueType_e type) noexcept;

// A texture of the renderer and its size in pixels. Not owned: the host keeps the texture alive while it is displayed.
struct ImageRef_t
{
    ImTextureID Texture = {};
    float Width         = 0.0f;
    float Height        = 0.0f;

    bool IsValid() const { return Texture != ImTextureID{}; }

    friend bool operator==(const ImageRef_t &left, const ImageRef_t &right) { return left.Texture == right.Texture && left.Width == right.Width && left.Height == right.Height; }
    friend bool operator!=(const ImageRef_t &left, const ImageRef_t &right) { return !(left == right); }
};

class Value_t
{
  public:
    // A null value.
    Value_t() = default;

    // Implicit on purpose: `viewModel.Set("Count", 3)` reads naturally. Every integer type is stored as an int64_t (an unsigned value above the maximum of
    // int64_t saturates); every floating point type is stored as a double; `char *` and string views are copied.
    Value_t(bool value)
        : _Data(value)
    {
    }

    template <typename T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>, int> = 0>
    Value_t(T value)
        : _Data(_ToInt64(value))
    {
    }

    template <typename T, std::enable_if_t<std::is_floating_point_v<T>, int> = 0>
    Value_t(T value)
        : _Data(static_cast<double>(value))
    {
    }

    // A null pointer gives an empty string.
    Value_t(const char *value)
        : _Data(std::string(value == nullptr ? "" : value))
    {
    }

    Value_t(std::string value)
        : _Data(std::move(value))
    {
    }

    Value_t(std::string_view value)
        : _Data(std::string(value))
    {
    }

    Value_t(const ImageRef_t &value)
        : _Data(value)
    {
    }

    // Pointers are not converted to bool: use FromList(), FromViewModel() or FromCommand().
    template <typename T>
    Value_t(T *) = delete;

    // Borrowed values. A null pointer gives a null value.
    static Value_t FromList(const IList_t *list);
    static Value_t FromViewModel(ViewModel_t *viewModel);
    static Value_t FromCommand(const Command_t *command);

    ValueType_e Type() const { return static_cast<ValueType_e>(_Data.index()); }
    bool IsNull() const { return Type() == ValueType_e::Null; }

    // ----- Conversions ---------------------------------------------------------------------------------------------------------------
    // TryAs*() converts or returns an empty optional ("incompatible"); nothing is ever thrown. As*() returns `fallback` when the conversion fails.
    // A null value converts to nothing. The borrowed types (List, ViewModel, Command) and the image convert to nothing but themselves.
    // The rules, by target type:
    //  - Bool:   Bool itself. Int and Double: false for zero, true otherwise (a NaN or an infinite Double is incompatible). String: "true" or "1" give true,
    //            "false" or "0" give false, compared without regard to ASCII case; any other string is incompatible.
    //  - Int:    Int itself. Bool: 0 or 1. Double: accepted only when finite, without fractional part and in the range of int64_t (2.0 gives 2, 2.5 is
    //            incompatible; no silent truncation). String: decimal digits with an optional sign, nothing else (no space, no trailing text, no
    //            fraction), and the value must fit in an int64_t.
    //  - Double: Double itself. Int: converted (a magnitude above 2^53 may lose precision). Bool: 0 or 1. String: a decimal number as accepted by
    //            std::from_chars (sign, fraction, exponent), the whole string, finite result; "nan" and "inf" are incompatible.
    //  - String: String itself. Bool: "true" or "false". Int: decimal. Double: the shortest text that reads back as the same number (std::to_chars):
    //            3.0 gives "3", 2.5 gives "2.5".
    //  - Image, List, ViewModel, Command: only from the same type. AsImage() returns an empty ImageRef_t, AsList(), AsViewModel() and AsCommand()
    //            return nullptr for another type.
    std::optional<bool> TryAsBool() const;
    std::optional<int64_t> TryAsInt() const;
    std::optional<double> TryAsDouble() const;
    std::optional<std::string> TryAsString() const;

    bool AsBool(bool fallback = false) const { return TryAsBool().value_or(fallback); }
    int64_t AsInt(int64_t fallback = 0) const { return TryAsInt().value_or(fallback); }
    double AsDouble(double fallback = 0.0) const { return TryAsDouble().value_or(fallback); }
    std::string AsString(std::string fallback = {}) const;

    // The text of a String value without a copy, valid as long as this Value_t is neither modified nor destroyed. An empty view for any other type
    // (no conversion is done: use TryAsString() for that).
    std::string_view AsStringView() const;

    ImageRef_t AsImage() const;
    const IList_t *AsList() const;
    ViewModel_t *AsViewModel() const;
    const Command_t *AsCommand() const;

    // Same type and same content. There is no conversion (Int 1 is not equal to Double 1.0, nor to Bool true); a NaN is not equal to itself;
    // two borrowed values are equal when they point to the same object.
    friend bool operator==(const Value_t &left, const Value_t &right) { return left._Data == right._Data; }
    friend bool operator!=(const Value_t &left, const Value_t &right) { return !(left == right); }

  private:
    template <typename T>
    static int64_t _ToInt64(T value)
    {
        if constexpr (std::is_unsigned_v<T>)
        {
            constexpr auto kMax = static_cast<uint64_t>((std::numeric_limits<int64_t>::max)());
            return static_cast<uint64_t>(value) > kMax ? (std::numeric_limits<int64_t>::max)() : static_cast<int64_t>(value);
        }
        else
        {
            return static_cast<int64_t>(value);
        }
    }

    // The index of each alternative is the value of the matching ValueType_e.
    std::variant<std::monostate, bool, int64_t, double, std::string, ImageRef_t, const IList_t *, ViewModel_t *, const Command_t *> _Data;
};

// A sequence of values, implemented by the library (the adapters of std::vector and std::map, see Collection.h and ViewModel_t::List) or by the host.
// An IList_t is owned by what exposes it (usually the ViewModel that declared the list); a Value_t of type List only borrows it.
// Everything is read in the UI queue. What At() returns is borrowed under the rules of Value_t: valid until the list changes (the container is
// modified), and in any case only for the task or frame that produced it. Call Count() before At() and KeyAt(): it is where an implementation that
// caches what it hands out (the ViewModels of the elements) resynchronizes with its container. Implementations must not throw from Count(); an
// exception thrown by At() or KeyAt() is caught by the library and reported.
class IList_t
{
  public:
    // Number of elements.
    virtual size_t Count() const = 0;

    // The element at `index`: a ViewModel for a list of objects, a scalar otherwise. A null Value_t when `index` is out of bounds.
    virtual Value_t At(size_t index) const = 0;

    // The stable key of the element at `index`: an Int or a String that identifies the element, unchanged when other elements are inserted or removed.
    // Templates use it to keep the state of an element when the list changes. A null Value_t when `index` is out of bounds.
    virtual Value_t KeyAt(size_t index) const = 0;

  protected:
    // Never destroyed through this interface: a Value_t does not own its list.
    ~IList_t() = default;
};

} // namespace OverlayUi
