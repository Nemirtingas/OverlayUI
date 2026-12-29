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

#include "BuiltIns.h"
#include "SimpleControl.h"

#include <OverlayUi/UiQueue.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace OverlayUi::Details
{

namespace
{

// True when `format` is a printf format with exactly one conversion of the kind the slider passes (a number: d or i for an integer slider; f, F, e, E,
// g or G otherwise), with only flags, a width and a precision, and no other '%' than "%%". ImGui hands the format to printf: a "%s" from a view
// would read memory it should not.
bool IsSafeNumberFormat(std::string_view format, bool integer)
{
    bool found = false;
    for (size_t index = 0; index < format.size(); ++index)
    {
        if (format[index] != '%')
            continue;

        ++index;
        if (index < format.size() && format[index] == '%')
            continue;
        if (found)
            return false;

        while (index < format.size() && std::string_view("-+ #0").find(format[index]) != std::string_view::npos)
            ++index;
        while (index < format.size() && format[index] >= '0' && format[index] <= '9')
            ++index;
        if (index < format.size() && format[index] == '.')
        {
            ++index;
            while (index < format.size() && format[index] >= '0' && format[index] <= '9')
                ++index;
        }
        if (index >= format.size())
            return false;

        const char conversion = format[index];
        if (integer ? (conversion != 'd' && conversion != 'i') : (std::string_view("fFeEgG").find(conversion) == std::string_view::npos))
            return false;
        found = true;
    }
    return found;
}

int ClampToInt(double value)
{
    return static_cast<int>(std::clamp(std::llround(value), static_cast<long long>((std::numeric_limits<int>::min)()), static_cast<long long>((std::numeric_limits<int>::max)())));
}

// A slider that picks a number between Minimum and Maximum.
//  - Value:   bindable number. TwoWay: gets the choice of the user. With a literal the control keeps the choice itself.
//  - Minimum, Maximum: bindable numbers (defaults 0 and 1).
//  - Integer: literal bool: whole numbers (the slider moves by one) instead of fractions.
//  - Format:  literal printf format of the number drawn in the slider: one conversion, "%.2f" for the numbers (default "%.3f"), "%d" for the integers
//             (default). Another format is refused with a report and the default is used.
//  - Enabled, Width, Tooltip: see SimpleControl.h.
// The value is written only when the user moves the slider.
class Slider_t final : public SimpleControl_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Slider_t> &type)
    {
        type.Property("Value", &Slider_t::_Value).Describe("The number. Bind it TwoWay to get what the user picks");
        type.Property("Minimum", &Slider_t::_Minimum).Default(0.0).Describe("Smallest value");
        type.Property("Maximum", &Slider_t::_Maximum).Default(1.0).Describe("Largest value");
        type.Property("Integer", &Slider_t::_Integer).Describe("Whole numbers only");
        type.Property("Format", &Slider_t::_FormatSource).Describe("printf format of the number drawn in the slider, e.g. \"%.2f\" (\"%d\" for an Integer slider)");
        DeclareCommon(type);
    }

    void SaveState(ControlState_t &state) const override
    {
        SimpleControl_t::SaveState(state);
        if (_Edited)
            state.Set("Value", Value_t(*_Edited));
    }

    void RestoreState(const ControlState_t &state) override
    {
        SimpleControl_t::RestoreState(state);
        const Value_t *value = state.Find("Value");
        if (value != nullptr && value->TryAsDouble())
            _Edited = *value->TryAsDouble();
    }

  protected:
    void OnInitialized() override
    {
        // A literal is checked when the view is loaded; a binding (a translated text) when it is read and each time it changes.
        if (!_FormatSource.IsBound())
            _CheckFormat(_FormatSource.Get(BindingContext_t()));
    }

    void OnDraw(const DrawContext_t &context) override
    {
        const BindingContext_t &binding = context.Binding();
        if (_FormatSource.IsBound())
        {
            std::string source = _FormatSource.Get(binding);
            if (!_Checked || source != _CheckedSource)
                _CheckFormat(std::move(source));
        }
        const double value   = ReadEditable(_Value, _Edited, binding);
        const double minimum = _Minimum.Get(binding);
        const double maximum            = _Maximum.Get(binding);

        BeginItem(context);
        const float width = WidthOf(context);
        if (width != 0.0f)
            ImGui::SetNextItemWidth(width);

        if (_Integer)
        {
            int number = ClampToInt(value);
            if (ImGui::SliderInt(HiddenLabel(), &number, ClampToInt(minimum), ClampToInt(maximum), _Format.c_str()))
                WriteEditable(_Value, _Edited, binding, static_cast<double>(number));
        }
        else
        {
            double number = value;
            if (ImGui::SliderScalar(HiddenLabel(), ImGuiDataType_Double, &number, &minimum, &maximum, _Format.c_str()))
                WriteEditable(_Value, _Edited, binding, number);
        }
        EndItem(context);
    }

  private:
    // A format that is not safe is reported, and the default is used until it changes.
    void _CheckFormat(std::string source)
    {
        _Checked       = true;
        _CheckedSource = source;
        if (source.empty())
        {
            _Format = _Integer ? "%d" : "%.3f";
        }
        else if (!IsSafeNumberFormat(source, _Integer))
        {
            ReportUiError((Origin() + ": Slider: Format \"" + source + "\" is not a printf format with one " + (_Integer ? "integer" : "floating point") +
                           " conversion: the default is used")
                              .c_str());
            _Format = _Integer ? "%d" : "%.3f";
        }
        else
        {
            _Format = std::move(source);
        }
    }

    Bound_t<double> _Value;
    Bound_t<double> _Minimum = 0.0;
    Bound_t<double> _Maximum = 1.0;
    bool _Integer            = false;
    Bound_t<std::string> _FormatSource; // Format: a literal, a binding or a translated text.
    std::string _Format = "%.3f";       // What ImGui receives: the checked format, or the default.
    std::string _CheckedSource;
    bool _Checked = false;

    std::optional<double> _Edited;
};

} // namespace

void RegisterSlider(ControlRegistry_t &registry)
{
    registry.Register<Slider_t>("Slider");
}

} // namespace OverlayUi::Details
