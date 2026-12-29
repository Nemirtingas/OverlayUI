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

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Converters
// ----------
// A converter sits between a binding and the control: it turns the value read from the source into the value the control shows (`Not`, `Format`...),
// and, when it has an inverse, the value the control writes back into the value the source stores. A binding names it (`Converter=Not`) and may give it
// a literal parameter (`ConverterParameter='{0} items'`). See Binding.h.
//
// A converter function receives the value and the parameter (Null when the binding has none) and returns the converted value, or an empty optional
// when it cannot convert this value ("rejected": the binding reports it once and uses its fallback). It may also throw: the exception is caught by
// Converter_t::Convert, which never throws, and the binding reports it once. A converter is never called with a null value: a binding whose source
// is null has no value to convert (Binding.h).
//
// Built-in converters (ConverterRegistry_t registers them unless told not to). "Rejected" means the empty optional.
//   Not          Bool -> Bool. The value is read as a bool (Value_t::TryAsBool: numbers and "true"/"false" strings work); rejected when incompatible.
//                Its inverse is the same function.
//   ToString     Any scalar -> String (Value_t::TryAsString). Rejected for an image, a list, a ViewModel and a command. Inverse: the same, so a
//                TextBox bound to an Int property writes a String that the property converts ("12" gives 12, "abc" is a TypeMismatch).
//   Format       Scalar -> String, with the parameter as the template. `{0}` is the value as ToString gives it; `{0:F2}` is a number (Int or Double)
//                with exactly 2 decimals (0 to 9, always a point, no locale); `{{` and `}}` are literal braces. Rejected for a template that is not a
//                String or that is malformed (a lone brace, `{1}`, `{0:X}`), and for a non-numeric value with `:F`. No inverse. Allocates the string.
//   IsEmpty      String, List or Image -> Bool: an empty string, a list without elements, an image without texture. Rejected for the other types.
//   IsNotEmpty   The opposite of IsEmpty.
//   Equals       Any -> Bool: is the value equal to the parameter? Same type: Value_t equality. Different types: the parameter is converted to the type
//                of the value (Value_t::TryAs*: `2` equals the String "2" and the Double 2.0; `'abc'` does not equal the Int 3) and compared; no
//                conversion possible gives false. Rejected when the parameter is null (the binding gave none).

namespace OverlayUi
{

class Localization_t;

enum class ConversionStatus_e
{
    Ok,
    Rejected, // The converter cannot convert this value (or has no function for this direction).
    Threw,    // The converter threw; `Error` holds what() of the exception.
};

// "Ok", "Rejected", "Threw". Never null.
const char *ToString(ConversionStatus_e status) noexcept;

struct ConversionResult_t
{
    ConversionStatus_e Status = ConversionStatus_e::Rejected;
    Value_t Value;     // The converted value when Status is Ok, null otherwise.
    std::string Error; // The message of the exception when Status is Threw.

    bool Ok() const { return Status == ConversionStatus_e::Ok; }
};

// A named conversion and its optional inverse. Immutable once built; a binding keeps it alive with a std::shared_ptr.
class Converter_t
{
  public:
    // value, parameter (null when the binding gives none) -> converted value, or an empty optional to reject the value.
    using Function_t = std::function<std::optional<Value_t>(const Value_t &value, const Value_t &parameter)>;

    // `convertBack` may be empty: the converter cannot be used by a TwoWay binding.
    Converter_t(std::string name, Function_t convert, Function_t convertBack = {});

    const std::string &Name() const { return _Name; }
    bool HasConvertBack() const { return static_cast<bool>(_ConvertBack); }

    // Source value -> value for the control. Never throws: an exception of the function is caught and gives Threw.
    ConversionResult_t Convert(const Value_t &value, const Value_t &parameter) const;

    // Value of the control -> value for the source. Rejected when there is no inverse. Never throws.
    ConversionResult_t ConvertBack(const Value_t &value, const Value_t &parameter) const;

  private:
    static ConversionResult_t _Run(const Function_t &function, const Value_t &value, const Value_t &parameter);

    std::string _Name;
    Function_t _Convert;
    Function_t _ConvertBack;
};

// The converters a binding can name. Owned by the host (UiHost_t); a binding looks its converter up once, when it is created, and keeps it
// alive: unregistering or replacing a converter does not change the bindings that already use it. UI queue only (asserted in Debug). Not copyable.
class ConverterRegistry_t
{
  public:
    // Registers the built-in converters (see above) unless `registerBuiltIns` is false.
    explicit ConverterRegistry_t(bool registerBuiltIns = true);
    ~ConverterRegistry_t();

    ConverterRegistry_t(const ConverterRegistry_t &)            = delete;
    ConverterRegistry_t &operator=(const ConverterRegistry_t &) = delete;

    // Registers a converter. Returns false, and registers nothing, when the name is not an identifier (letters, digits, '_', not starting with a digit:
    // the rule of the names of members), when it is already registered (Unregister it first to replace it, a built-in included) or when `convert` is empty.
    bool Register(std::string_view name, Converter_t::Function_t convert, Converter_t::Function_t convertBack = {});

    // Returns false when no converter has this name.
    bool Unregister(std::string_view name);

    // The converter registered under `name`, or null.
    std::shared_ptr<const Converter_t> Find(std::string_view name) const;

    // The registered names, in registration order (the built-ins first).
    std::vector<std::string> Names() const;

    // The languages that the `{Tr Key, ...}` bindings read (Localization.h), looked up when such a binding is created and kept alive by it. UiHost_t
    // gives its own. Null: a `{Tr ...}` binding cannot be created.
    void SetLocalization(std::shared_ptr<const Localization_t> localization) { _Localization = std::move(localization); }
    const std::shared_ptr<const Localization_t> &Localization() const { return _Localization; }

  private:
    bool _Add(std::string_view name, Converter_t::Function_t convert, Converter_t::Function_t convertBack);

    std::vector<std::shared_ptr<const Converter_t>> _Converters;
    std::shared_ptr<const Localization_t> _Localization;
};

} // namespace OverlayUi
