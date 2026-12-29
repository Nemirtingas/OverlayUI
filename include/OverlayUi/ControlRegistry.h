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

#include <OverlayUi/Binding.h>
#include <OverlayUi/Control.h>
#include <OverlayUi/Converter.h>
#include <OverlayUi/Document.h>
#include <OverlayUi/Value.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// Control types and their property tables
// ---------------------------------------
// A control type is a name, a factory and a table of properties. The table is declared in C++ by the control itself, with pointers to its members, and
// is the only thing the loader knows about the control: it validates the document with it (names, kinds of values, bindings, required properties), and
// fills the members of every instance from it. A control never sees the document, and nothing here exposes nlohmann-json, so a host declares its own
// controls exactly like the library does:
//
//     class Gauge_t : public OverlayUi::Control_t
//     {
//       public:
//         static void Declare(OverlayUi::ControlTypeBuilder_t<Gauge_t> &type)
//         {
//             type.Property("Value", &Gauge_t::_Value).Required().Describe("Between 0 and 1");     // Bound_t<double>: bindable
//             type.Property("Label", &Gauge_t::_Label).Default(std::string("Gauge"));
//             type.Property("Size", &Gauge_t::_Size).Default(ImVec2(100.0f, 20.0f));               // ImVec2: literal [w, h]
//             type.Enum("Direction", &Gauge_t::_Direction, {{"Left", Direction_e::Left}, {"Right", Direction_e::Right}});
//         }
//
//       protected:
//         void OnDraw(OverlayUi::DrawContext_t &context) override { ... _Value.Get(context.Binding()) ... }
//
//       private:
//         OverlayUi::Bound_t<double> _Value;
//         OverlayUi::Bound_t<std::string> _Label;
//         ImVec2 _Size;
//         Direction_e _Direction = Direction_e::Left;
//     };
//
//     controls.Register<Gauge_t>("Gauge");
//
// Kinds of properties
// -------------------
//  - Property(name, &C::member) with a member of type:
//      Bound_t<T> (T: bool, integers, float, double, std::string, ImageRef_t, Value_t): bindable. A string is a literal or a binding in the short form
//                 ("{Binding X}"; "{{" escapes), an object with a "Binding" member is the object form, a boolean or a number is a literal.
//      bool, integers, float, double, std::string: literal only. A binding there is a NotBindable error.
//      ImVec2:     literal only: [x, y], or the string "x, y".
//  - Enum(name, &C::member, {{"Name", value}, ...}):  a string among the names. Literal only.
//  - Flags(name, &C::member, {{"Name", bit}, ...}): an array of names, or one string "A|B". The bits are ORed. Literal only.
//  - Content(name):  one child control (an object with a "Type"). The children go to Control_t::Children() with the slot of the property.
//  - Children(name): an array of child controls. Same.
//  - Template(name, &C::member): a control description to instantiate several times (std::shared_ptr<const ControlDesc_t>), e.g. an ItemTemplate.
//                    It is validated with the document, but not instantiated: the control calls ControlDesc_t::Instantiate() for each element. A
//                    template is a name scope of its own.
//  - Reference(name, &C::member, resolver): a literal string looked up at load time (a registered renderer, for example) into a
//                    std::shared_ptr<const T>; T has a `const std::string &Name() const`. The resolver records the error when the name is unknown.
//  - FreeProperties(&C::member): not a property but a permission. The type accepts the members of its nodes that the table does not declare
//                    (`{"Type": "Custom", "Renderer": "Graph", "Color": "...", "Values": "{Binding Fps}"}`): each one is a literal (a boolean, a number, a
//                    string) or a binding, prepared at load time like a bindable property (an error has its JSON pointer), and given to the control in a
//                    FreeProperties_t member. Without it, a member that the table does not declare is an UnknownProperty error.
// Modifiers (chained on what the declaration returns; do not keep the reference): Required(), Default(value), Describe(text).
// A property that is absent from the document gets its default: Default(value) when given, otherwise the value of a default constructed member
// (Bound_t<T>{}: the literal T{}). The defaults are applied to every instance, so the table, not the member initializer, is the reference.
//
// The base properties (Name, Class, Visible, DataContext: Control.h) are declared for every type, before the type's own.
//
// Threads: the registry and the tables are used in the UI queue (registration included, so the constructor of ControlRegistry_t, which registers the
// built-in controls, runs in the queue too).

namespace OverlayUi
{

class ControlDesc_t;
class CustomRendererRegistry_t;
class SvgLibrary_t;

enum class PropertyKind_e
{
    Value,    // A member filled from a literal or a binding.
    Content,  // One child control.
    Children, // An array of child controls.
    Template, // A control description, instantiated by the control.
};

// The type of value a property takes, for validation messages and DescribeControls.
enum class PropertyType_e
{
    Bool,
    Int,
    Double,
    String,
    Image,
    Any,     // Bound_t<Value_t>: any value, a list, a command, a ViewModel.
    Vec2,    // ImVec2.
    Enum,    // One name among EnumNames().
    Flags,   // Names among EnumNames(), ORed.
    Control, // Content, Template.
    Controls // Children.
};

// "Bool", "Int", "Double", "String", "Image", "Any", "Vec2", "Enum", "Flags", "Control", "Controls". Never null.
const char *ToString(PropertyType_e type) noexcept;

// Where the loader is when it prepares a value: the converters for the bindings, the JSON pointer of the value, and where the errors go. Given to the
// property accessors; a host never builds one.
class LoadContext_t
{
  public:
    LoadContext_t(
        const ConverterRegistry_t *converters,
        std::vector<LoadError_t> *errors,
        std::string pointer,
        const CustomRendererRegistry_t *customRenderers = nullptr,
        const SvgLibrary_t *svgs                        = nullptr)
        : _Converters(converters)
        , _Errors(errors)
        , _Pointer(std::move(pointer))
        , _CustomRenderers(customRenderers)
        , _Svgs(svgs)
    {
    }

    const ConverterRegistry_t *Converters() const { return _Converters; }
    // The draw functions of the `Custom` control (LoadOptions_t::CustomRenderers); null when the host gave none.
    const CustomRendererRegistry_t *CustomRenderers() const { return _CustomRenderers; }
    // The SVG sources of the `Svg` control (LoadOptions_t::Svgs); null when the host gave none.
    const SvgLibrary_t *Svgs() const { return _Svgs; }
    const std::string &Pointer() const { return _Pointer; }

    // Records an error at the pointer of the value, or at a token below it (a member of a binding object: "Mode").
    void Fail(LoadErrorKind_e kind, std::string message, std::string_view token = {}) const;

    // A context for a value below this one (a member of an object, an item of an array).
    LoadContext_t Below(std::string_view token) const;
    LoadContext_t Below(size_t index) const;

  private:
    const ConverterRegistry_t *_Converters;
    std::vector<LoadError_t> *_Errors;
    std::string _Pointer;
    const CustomRendererRegistry_t *_CustomRenderers;
    const SvgLibrary_t *_Svgs;
};

// The properties of a node that the table of its type does not declare, for a type that accepts them (ControlTypeBuilder_t::FreeProperties). Each one is
// a Bound_t<Value_t>: a literal (a boolean, a number, a string) or a binding, so a list, a ViewModel or a command can be bound too. The values keep the rules
// of Value_t: a list, a ViewModel and a command are borrowed, only valid for the frame that read them. A binding is reported once, like any other.
class FreeProperties_t
{
  public:
    struct Entry_t
    {
        std::string Name;
        Bound_t<Value_t> Value;
    };

    bool IsEmpty() const { return _Entries.empty(); }
    // In document order.
    const std::vector<Entry_t> &Entries() const { return _Entries; }
    // Null when the node does not have the property.
    const Entry_t *Find(std::string_view name) const;

    // The value read in `context`; null when the property is absent (use Find to tell an absent property from a null one).
    Value_t Get(std::string_view name, const BindingContext_t &context) const;
    // Writes back a TwoWay binding. NotBound for a literal and for an absent property.
    BoundSetStatus_e Set(std::string_view name, const BindingContext_t &context, const Value_t &value) const;

    // For the loader.
    void Add(std::string name, Bound_t<Value_t> value);

  private:
    std::vector<Entry_t> _Entries;
};

namespace Details
{

// A value validated by the loader, ready to be copied into a control. Immutable, shared by all the instances of a description.
struct PreparedValue_t
{
    virtual ~PreparedValue_t() = default;
};

template <typename V>
struct PreparedOf_t final : PreparedValue_t
{
    explicit PreparedOf_t(V value)
        : Value(std::move(value))
    {
    }

    V Value;
};

// What a property does with a document value and a control, behind a table entry. The library implements it with templates (member pointers) for the
// kinds above; it is an extension point only through ControlTypeBuilder_t.
class PropertyAccessor_t
{
  public:
    virtual ~PropertyAccessor_t() = default;

    // Validates `value` and makes the prepared value; null after recording the errors in `context`. Not used for Content and Children.
    virtual std::shared_ptr<const PreparedValue_t> Prepare(const DocValue_t &value, const LoadContext_t &context) const = 0;

    // The prepared value of an absent property.
    virtual std::shared_ptr<const PreparedValue_t> PrepareDefault() const = 0;

    // The default, for DescribeControls.
    virtual DocValue_t DescribeDefault() const = 0;

    // Copies the prepared value into the member of `control` (whose type is the one the accessor was declared for).
    virtual void Apply(Control_t &control, const PreparedValue_t &prepared) const = 0;

    // The current value, for snapshots.
    virtual PropertySnapshot_t Snapshot(const Control_t &control, const BindingContext_t &context) const = 0;
};

// ----- Helpers implemented in the library (no nlohmann-json here) ------------------------------------------------------------------------

// Fills `spec` from a binding object ({"Binding": "Path", "Mode": ...}); records the errors (with the member's pointer). Sets spec.Origin.
bool ParseBindingObject(const DocValue_t &object, const LoadContext_t &context, BindingSpec_t &spec);

// True for an object with a "Binding" (or "Path") member: the object form of a binding.
bool IsBindingObject(const DocValue_t &value);

// For a literal-only property: records NotBindable and returns true when `value` is a binding (a string "{Binding ...}" or a binding object).
bool RejectBinding(const DocValue_t &value, const LoadContext_t &context);

// A literal-only value written as a string: its text, without the escaping brace. Records NotBindable for a binding, InvalidBinding for a malformed one.
std::optional<std::string> LiteralText(const std::string &text, const LoadContext_t &context);

// [x, y] or "x, y".
std::optional<ImVec2> ParseVec2(const DocValue_t &value, const LoadContext_t &context);

// The value of a name in an enum table; records InvalidValue with the list of the names.
std::optional<int64_t> ParseEnum(const DocValue_t &value, const std::vector<std::pair<std::string, int64_t>> &names, const LoadContext_t &context);
std::optional<int64_t> ParseFlags(const DocValue_t &value, const std::vector<std::pair<std::string, int64_t>> &names, const LoadContext_t &context);
std::string EnumName(int64_t value, const std::vector<std::pair<std::string, int64_t>> &names);
std::string FlagsText(int64_t value, const std::vector<std::pair<std::string, int64_t>> &names);

std::string DescribeVec2(const ImVec2 &value);

// "expected a Bool, got an Array"
std::string ExpectedMessage(const char *expected, const DocValue_t &value);

template <typename T>
inline constexpr bool IsLiteralType_v = IsPropertyVariable_v<T> && !std::is_same_v<T, ImageRef_t>;

template <typename T>
constexpr PropertyType_e PropertyTypeOf()
{
    if constexpr (std::is_same_v<T, Value_t>)
        return PropertyType_e::Any;
    else if constexpr (std::is_same_v<T, bool>)
        return PropertyType_e::Bool;
    else if constexpr (std::is_integral_v<T>)
        return PropertyType_e::Int;
    else if constexpr (std::is_floating_point_v<T>)
        return PropertyType_e::Double;
    else if constexpr (std::is_same_v<T, ImageRef_t>)
        return PropertyType_e::Image;
    else
        return PropertyType_e::String;
}

// A Bound_t<T> from a document value.
template <typename T>
std::optional<Bound_t<T>> PrepareBound(const DocValue_t &value, const LoadContext_t &context)
{
    switch (value.Kind())
    {
        case DocKind_e::String:
        {
            BindingTextResult_t parsed = ParseBindingString(value.GetString());
            if (parsed.Kind == BindingTextKind_e::Error)
            {
                context.Fail(LoadErrorKind_e::InvalidBinding, "malformed binding: " + parsed.Error.Message + " (at byte " + std::to_string(parsed.Error.Position) + ")");
                return std::nullopt;
            }
            if (parsed.Kind == BindingTextKind_e::Binding)
            {
                parsed.Spec.Origin       = context.Pointer();
                BoundResult_t<T> created = Bound_t<T>::FromSpec(parsed.Spec, context.Converters());
                if (!created.Ok)
                {
                    context.Fail(LoadErrorKind_e::InvalidBinding, created.Error.Message);
                    return std::nullopt;
                }
                return std::move(created.Bound);
            }

            BoundResult_t<T> literal = Bound_t<T>::FromLiteral(Value_t(std::move(parsed.Literal)));
            if (!literal.Ok)
            {
                context.Fail(LoadErrorKind_e::InvalidValue, literal.Error.Message);
                return std::nullopt;
            }
            return std::move(literal.Bound);
        }

        case DocKind_e::Object:
        {
            BindingSpec_t spec;
            if (!ParseBindingObject(value, context, spec))
                return std::nullopt;

            BoundResult_t<T> created = Bound_t<T>::FromSpec(spec, context.Converters());
            if (!created.Ok)
            {
                context.Fail(LoadErrorKind_e::InvalidBinding, created.Error.Message);
                return std::nullopt;
            }
            return std::move(created.Bound);
        }

        case DocKind_e::Array: context.Fail(LoadErrorKind_e::InvalidValue, ExpectedMessage(BoundTypeName<T>(), value)); return std::nullopt;

        default:
        {
            BoundResult_t<T> literal = Bound_t<T>::FromLiteral(*value.ToValue());
            if (!literal.Ok)
            {
                context.Fail(LoadErrorKind_e::InvalidValue, literal.Error.Message);
                return std::nullopt;
            }
            return std::move(literal.Bound);
        }
    }
}

// A literal T (bool, integer, floating point, std::string) from a document value.
template <typename T>
std::optional<T> PrepareLiteral(const DocValue_t &value, const LoadContext_t &context)
{
    if (IsBindingObject(value))
    {
        RejectBinding(value, context);
        return std::nullopt;
    }

    std::optional<Value_t> scalar;
    if (value.IsString())
    {
        std::optional<std::string> text = LiteralText(value.GetString(), context);
        if (!text)
            return std::nullopt;
        scalar = Value_t(std::move(*text));
    }
    else
    {
        scalar = value.ToValue();
    }

    if (scalar && !scalar->IsNull())
    {
        std::optional<T> converted = ConvertFromValue<T>(*scalar);
        if (converted)
            return converted;
    }

    context.Fail(LoadErrorKind_e::InvalidValue, ExpectedMessage(BoundTypeName<T>(), value));
    return std::nullopt;
}

template <typename C, typename V>
class MemberAccessor_t : public PropertyAccessor_t
{
  public:
    MemberAccessor_t(V C::*member, V defaultValue)
        : _Member(member)
        , _Default(std::make_shared<PreparedOf_t<V>>(std::move(defaultValue)))
    {
    }

    std::shared_ptr<const PreparedValue_t> PrepareDefault() const override { return _Default; }

    void Apply(Control_t &control, const PreparedValue_t &prepared) const override { static_cast<C &>(control).*_Member = static_cast<const PreparedOf_t<V> &>(prepared).Value; }

  protected:
    const V &_Get(const Control_t &control) const { return static_cast<const C &>(control).*_Member; }
    const V &_DefaultValue() const { return _Default->Value; }

    static std::shared_ptr<const PreparedValue_t> _Make(V value) { return std::make_shared<PreparedOf_t<V>>(std::move(value)); }

    V C::*_Member;
    std::shared_ptr<const PreparedOf_t<V>> _Default;
};

template <typename C, typename T>
class BoundAccessor_t final : public MemberAccessor_t<C, Bound_t<T>>
{
    using Base_t = MemberAccessor_t<C, Bound_t<T>>;

  public:
    using Base_t::Base_t;

    std::shared_ptr<const PreparedValue_t> Prepare(const DocValue_t &value, const LoadContext_t &context) const override
    {
        std::optional<Bound_t<T>> bound = PrepareBound<T>(value, context);
        return bound ? Base_t::_Make(std::move(*bound)) : nullptr;
    }

    DocValue_t DescribeDefault() const override
    {
        const Bound_t<T> &value = Base_t::_DefaultValue();
        if (value.IsBound())
            return DocValue_t::String(value.Binding()->Describe());
        return DocValue_t::FromValue(Value_t(value.Literal()));
    }

    PropertySnapshot_t Snapshot(const Control_t &control, const BindingContext_t &context) const override
    {
        const Bound_t<T> &bound = Base_t::_Get(control);
        PropertySnapshot_t snapshot;
        snapshot.Value   = Value_t(bound.Get(context));
        snapshot.IsBound = bound.IsBound();
        if (bound.IsBound())
            snapshot.Binding = bound.Binding()->Describe();
        snapshot.Status = bound.LastStatus();
        return snapshot;
    }
};

template <typename C, typename T>
class LiteralAccessor_t final : public MemberAccessor_t<C, T>
{
    using Base_t = MemberAccessor_t<C, T>;

  public:
    using Base_t::Base_t;

    std::shared_ptr<const PreparedValue_t> Prepare(const DocValue_t &value, const LoadContext_t &context) const override
    {
        if constexpr (std::is_same_v<T, ImVec2>)
        {
            std::optional<ImVec2> vec = ParseVec2(value, context);
            return vec ? Base_t::_Make(*vec) : nullptr;
        }
        else
        {
            std::optional<T> literal = PrepareLiteral<T>(value, context);
            return literal ? Base_t::_Make(std::move(*literal)) : nullptr;
        }
    }

    DocValue_t DescribeDefault() const override
    {
        if constexpr (std::is_same_v<T, ImVec2>)
            return DocValue_t::Array({DocValue_t::Double(Base_t::_DefaultValue().x), DocValue_t::Double(Base_t::_DefaultValue().y)});
        else
            return DocValue_t::FromValue(Value_t(Base_t::_DefaultValue()));
    }

    PropertySnapshot_t Snapshot(const Control_t &control, const BindingContext_t &) const override
    {
        PropertySnapshot_t snapshot;
        if constexpr (std::is_same_v<T, ImVec2>)
            snapshot.Value = Value_t(DescribeVec2(Base_t::_Get(control)));
        else
            snapshot.Value = Value_t(Base_t::_Get(control));
        return snapshot;
    }
};

// Enum (one name) or Flags (names ORed): E is an enumeration or an integer type.
template <typename C, typename E>
class NamedAccessor_t final : public MemberAccessor_t<C, E>
{
    using Base_t = MemberAccessor_t<C, E>;

  public:
    NamedAccessor_t(E C::*member, E defaultValue, std::vector<std::pair<std::string, int64_t>> names, bool flags)
        : Base_t(member, defaultValue)
        , _Names(std::move(names))
        , _Flags(flags)
    {
    }

    std::shared_ptr<const PreparedValue_t> Prepare(const DocValue_t &value, const LoadContext_t &context) const override
    {
        const std::optional<int64_t> parsed = _Flags ? ParseFlags(value, _Names, context) : ParseEnum(value, _Names, context);
        return parsed ? Base_t::_Make(static_cast<E>(*parsed)) : nullptr;
    }

    DocValue_t DescribeDefault() const override { return DocValue_t::String(_Text(Base_t::_DefaultValue())); }

    PropertySnapshot_t Snapshot(const Control_t &control, const BindingContext_t &) const override
    {
        PropertySnapshot_t snapshot;
        snapshot.Value = Value_t(_Text(Base_t::_Get(control)));
        return snapshot;
    }

  private:
    std::string _Text(E value) const { return _Flags ? FlagsText(static_cast<int64_t>(value), _Names) : EnumName(static_cast<int64_t>(value), _Names); }

    std::vector<std::pair<std::string, int64_t>> _Names;
    bool _Flags;
};

// A Template property: the prepared value is made by the loader (it compiles the description); the accessor only copies it.
template <typename C>
class TemplateAccessor_t final : public MemberAccessor_t<C, std::shared_ptr<const ControlDesc_t>>
{
    using Base_t = MemberAccessor_t<C, std::shared_ptr<const ControlDesc_t>>;

  public:
    explicit TemplateAccessor_t(std::shared_ptr<const ControlDesc_t> C::*member)
        : Base_t(member, nullptr)
    {
    }

    std::shared_ptr<const PreparedValue_t> Prepare(const DocValue_t &, const LoadContext_t &) const override { return nullptr; }
    DocValue_t DescribeDefault() const override { return DocValue_t(); }
    PropertySnapshot_t Snapshot(const Control_t &, const BindingContext_t &) const override { return {}; }
};

// The prepared value of a Template property (what TemplateAccessor_t::Apply copies).
std::shared_ptr<const PreparedValue_t> WrapTemplate(std::shared_ptr<const ControlDesc_t> description);

// A Reference property: a literal string that `resolver` turns into a shared object at load time (the object is kept alive by the view). T has a Name().
template <typename C, typename T>
class ReferenceAccessor_t final : public MemberAccessor_t<C, std::shared_ptr<const T>>
{
    using Base_t = MemberAccessor_t<C, std::shared_ptr<const T>>;

  public:
    using Resolver_t = std::function<std::shared_ptr<const T>(const std::string &name, const LoadContext_t &context)>;

    ReferenceAccessor_t(std::shared_ptr<const T> C::*member, std::shared_ptr<const T> defaultValue, Resolver_t resolver)
        : Base_t(member, std::move(defaultValue))
        , _Resolver(std::move(resolver))
    {
    }

    std::shared_ptr<const PreparedValue_t> Prepare(const DocValue_t &value, const LoadContext_t &context) const override
    {
        if (IsBindingObject(value) || !value.IsString())
        {
            if (!RejectBinding(value, context))
                context.Fail(LoadErrorKind_e::InvalidValue, ExpectedMessage("String", value));
            return nullptr;
        }

        const std::optional<std::string> text = LiteralText(value.GetString(), context);
        if (!text)
            return nullptr;

        std::shared_ptr<const T> resolved = _Resolver(*text, context);
        return resolved ? Base_t::_Make(std::move(resolved)) : nullptr;
    }

    DocValue_t DescribeDefault() const override { return DocValue_t::String(_Name(Base_t::_DefaultValue())); }

    PropertySnapshot_t Snapshot(const Control_t &control, const BindingContext_t &) const override
    {
        PropertySnapshot_t snapshot;
        snapshot.Value = Value_t(_Name(Base_t::_Get(control)));
        return snapshot;
    }

  private:
    static std::string _Name(const std::shared_ptr<const T> &object) { return object ? object->Name() : std::string(); }

    Resolver_t _Resolver;
};

// What the loader does with the free properties of a type (ControlTypeBuilder_t::FreeProperties): fills the member of the control, and reads it for snapshots.
class FreePropertiesAccessor_t
{
  public:
    virtual ~FreePropertiesAccessor_t() = default;

    virtual void Apply(Control_t &control, const FreeProperties_t &properties) const = 0;
    virtual const FreeProperties_t &Get(const Control_t &control) const              = 0;
};

template <typename C>
class FreePropertiesMember_t final : public FreePropertiesAccessor_t
{
  public:
    explicit FreePropertiesMember_t(FreeProperties_t C::*member)
        : _Member(member)
    {
    }

    void Apply(Control_t &control, const FreeProperties_t &properties) const override { static_cast<C &>(control).*_Member = properties; }
    const FreeProperties_t &Get(const Control_t &control) const override { return static_cast<const C &>(control).*_Member; }

  private:
    FreeProperties_t C::*_Member;
};

class TypeBuilderCore_t;

} // namespace Details

// One entry of a property table.
class PropertyInfo_t
{
  public:
    const std::string &Name() const { return _Name; }
    PropertyKind_e Kind() const { return _Kind; }
    PropertyType_e Type() const { return _Type; }
    bool IsBindable() const { return _Bindable; }
    bool IsRequired() const { return _Required; }
    const std::string &Description() const { return _Description; }
    // The names of an Enum or Flags property, in declaration order.
    const std::vector<std::pair<std::string, int64_t>> &EnumNames() const { return _EnumNames; }
    // The slot of a Content or Children property (0, 1... in the order of the content properties of the type); Control_t::kNoSlot otherwise.
    size_t Slot() const { return _Slot; }
    // The default (Null for the content properties).
    DocValue_t DescribeDefault() const;

    // Base properties (Name, Class) are handled by the loader itself; they have no accessor.
    const Details::PropertyAccessor_t *Accessor() const { return _Accessor.get(); }
    const std::shared_ptr<const Details::PreparedValue_t> &PreparedDefault() const { return _PreparedDefault; }

    // ----- Modifiers, chained on the declaration ------------------------------------------------------------------------------------------
    PropertyInfo_t &Required(bool required = true)
    {
        _Required = required;
        return *this;
    }

    PropertyInfo_t &Describe(std::string text)
    {
        _Description = std::move(text);
        return *this;
    }

  private:
    friend class Details::TypeBuilderCore_t;
    template <typename C>
    friend class ControlTypeBuilder_t;
    template <typename C, typename V>
    friend class PropertyDeclaration_t;

    std::string _Name;
    PropertyKind_e _Kind = PropertyKind_e::Value;
    PropertyType_e _Type = PropertyType_e::Any;
    bool _Bindable       = false;
    bool _Required       = false;
    std::string _Description;
    std::vector<std::pair<std::string, int64_t>> _EnumNames;
    size_t _Slot = Control_t::kNoSlot;
    std::shared_ptr<const Details::PropertyAccessor_t> _Accessor;
    std::shared_ptr<const Details::PreparedValue_t> _PreparedDefault;
};

// A registered control type: its name, its factory and its property table (base properties first). Immutable once registered; shared with the
// descriptions made from it (a view keeps its types alive even if the host unregisters them).
class ControlType_t
{
  public:
    using Factory_t = std::function<std::unique_ptr<Control_t>()>;

    const std::string &Name() const { return _Name; }
    const std::vector<std::unique_ptr<PropertyInfo_t>> &Properties() const { return _Properties; }
    const PropertyInfo_t *Find(std::string_view name) const;
    // Number of content slots (Content and Children properties).
    size_t SlotCount() const { return _SlotCount; }
    // True when the type accepts the members that its table does not declare (ControlTypeBuilder_t::FreeProperties).
    bool AcceptsFreeProperties() const { return _Free != nullptr; }
    const Details::FreePropertiesAccessor_t *FreeAccessor() const { return _Free.get(); }
    const std::string &FreePropertiesDescription() const { return _FreeDescription; }

    // A new control (the code of the host: may throw; the loader catches).
    std::unique_ptr<Control_t> Create() const { return _Factory(); }

    // {"Type":"Window","Properties":[{"Name":"Title","Type":"String","Bindable":true,"Required":false,"Default":""}, ...]}
    std::string Describe() const;

  private:
    friend class Details::TypeBuilderCore_t;

    std::string _Name;
    Factory_t _Factory;
    std::vector<std::unique_ptr<PropertyInfo_t>> _Properties;
    size_t _SlotCount = 0;
    std::shared_ptr<const Details::FreePropertiesAccessor_t> _Free;
    std::string _FreeDescription;
};

namespace Details
{

// The part of the builder that does not depend on the control class.
class TypeBuilderCore_t
{
  public:
    TypeBuilderCore_t(std::string name, ControlType_t::Factory_t factory);

    PropertyInfo_t &Add(std::string_view name, PropertyKind_e kind, PropertyType_e type, bool bindable, std::shared_ptr<const PropertyAccessor_t> accessor);
    PropertyInfo_t &Add(std::string_view name, std::vector<std::pair<std::string, int64_t>> names, PropertyType_e type, std::shared_ptr<const PropertyAccessor_t> accessor);

    // The type accepts free properties (declared twice: an error of the declaration).
    void SetFreeProperties(std::shared_ptr<const FreePropertiesAccessor_t> accessor, std::string description);

    // Errors of the declaration (an invalid or repeated property name): the type is refused at registration, and the reason logged.
    const std::string &Error() const { return _Error; }

    // Computes the prepared defaults. Null when the declaration had an error.
    std::shared_ptr<const ControlType_t> Finish();

  private:
    std::unique_ptr<ControlType_t> _Type;
    std::string _Error;
};

void DeclareBaseProperties(TypeBuilderCore_t &builder);

} // namespace Details

// What a property declaration returns: the entry, plus Default() typed by the member.
template <typename C, typename V>
class PropertyDeclaration_t
{
  public:
    PropertyDeclaration_t(PropertyInfo_t &info, std::function<std::shared_ptr<const Details::PropertyAccessor_t>(V)> remake)
        : _Info(info)
        , _Remake(std::move(remake))
    {
    }

    PropertyDeclaration_t &Required(bool required = true)
    {
        _Info.Required(required);
        return *this;
    }

    PropertyDeclaration_t &Describe(std::string text)
    {
        _Info.Describe(std::move(text));
        return *this;
    }

    // The value of the property when it is absent from the document. For a Bound_t<T>, a T (a literal).
    template <typename D>
    PropertyDeclaration_t &Default(D &&value)
    {
        _Info._Accessor = _Remake(V(std::forward<D>(value)));
        return *this;
    }

    PropertyInfo_t &Info() { return _Info; }

  private:
    PropertyInfo_t &_Info;
    std::function<std::shared_ptr<const Details::PropertyAccessor_t>(V)> _Remake;
};

// Given to `static void C::Declare(ControlTypeBuilder_t<C> &)`.
template <typename C>
class ControlTypeBuilder_t
{
    static_assert(std::is_base_of_v<Control_t, C>, "OverlayUi::ControlTypeBuilder_t<C>: C must derive from Control_t");

  public:
    explicit ControlTypeBuilder_t(Details::TypeBuilderCore_t &core)
        : _Core(core)
    {
    }

    // A bindable property.
    template <typename T>
    PropertyDeclaration_t<C, Bound_t<T>> Property(std::string_view name, Bound_t<T> C::*member)
    {
        auto remake = [member](Bound_t<T> value) -> std::shared_ptr<const Details::PropertyAccessor_t>
        { return std::make_shared<Details::BoundAccessor_t<C, T>>(member, std::move(value)); };
        PropertyInfo_t &info = _Core.Add(name, PropertyKind_e::Value, Details::PropertyTypeOf<T>(), true, remake(Bound_t<T>()));
        return PropertyDeclaration_t<C, Bound_t<T>>(info, remake);
    }

    // A literal property: bool, integers, floating point numbers, std::string, ImVec2.
    template <typename T, std::enable_if_t<Details::IsLiteralType_v<T> || std::is_same_v<T, ImVec2>, int> = 0>
    PropertyDeclaration_t<C, T> Property(std::string_view name, T C::*member)
    {
        auto remake = [member](T value) -> std::shared_ptr<const Details::PropertyAccessor_t>
        { return std::make_shared<Details::LiteralAccessor_t<C, T>>(member, std::move(value)); };
        constexpr PropertyType_e type = std::is_same_v<T, ImVec2> ? PropertyType_e::Vec2 : Details::PropertyTypeOf<T>();
        PropertyInfo_t &info          = _Core.Add(name, PropertyKind_e::Value, type, false, remake(T{}));
        return PropertyDeclaration_t<C, T>(info, remake);
    }

    // One name among `names`. The default is the value of the first name unless Default() says otherwise.
    template <typename E>
    PropertyDeclaration_t<C, E> Enum(std::string_view name, E C::*member, std::initializer_list<std::pair<const char *, E>> names)
    {
        return _Named(name, member, names, false);
    }

    // Names ORed. The default is no flag (0).
    template <typename E>
    PropertyDeclaration_t<C, E> Flags(std::string_view name, E C::*member, std::initializer_list<std::pair<const char *, E>> names)
    {
        return _Named(name, member, names, true);
    }

    // One child control, in the next content slot.
    PropertyInfo_t &Content(std::string_view name) { return _Core.Add(name, PropertyKind_e::Content, PropertyType_e::Control, false, nullptr); }

    // An array of child controls, in the next content slot.
    PropertyInfo_t &Children(std::string_view name) { return _Core.Add(name, PropertyKind_e::Children, PropertyType_e::Controls, false, nullptr); }

    // A literal string looked up at load time: `resolver` gets the text and returns the object that goes to the member (kept alive by the view), or an
    // empty pointer after recording the error with context.Fail (usually InvalidValue, at the pointer of the value). Required() and Describe() apply.
    template <typename T>
    PropertyDeclaration_t<C, std::shared_ptr<const T>>
    Reference(std::string_view name, std::shared_ptr<const T> C::*member, std::function<std::shared_ptr<const T>(const std::string &, const LoadContext_t &)> resolver)
    {
        auto remake = [member, resolver](std::shared_ptr<const T> value) -> std::shared_ptr<const Details::PropertyAccessor_t>
        { return std::make_shared<Details::ReferenceAccessor_t<C, T>>(member, std::move(value), resolver); };
        PropertyInfo_t &info = _Core.Add(name, PropertyKind_e::Value, PropertyType_e::String, false, remake(nullptr));
        return PropertyDeclaration_t<C, std::shared_ptr<const T>>(info, remake);
    }

    // The type accepts the members of its nodes that the table does not declare: they go to `member` (see "Kinds of properties"). Declared once.
    void FreeProperties(FreeProperties_t C::*member, std::string description = {})
    {
        _Core.SetFreeProperties(std::make_shared<Details::FreePropertiesMember_t<C>>(member), std::move(description));
    }

    // A control description that the control instantiates itself (ControlDesc_t::Instantiate), possibly several times.
    PropertyInfo_t &Template(std::string_view name, std::shared_ptr<const ControlDesc_t> C::*member)
    {
        return _Core.Add(name, PropertyKind_e::Template, PropertyType_e::Control, false, std::make_shared<Details::TemplateAccessor_t<C>>(member));
    }

  private:
    template <typename E>
    PropertyDeclaration_t<C, E> _Named(std::string_view name, E C::*member, std::initializer_list<std::pair<const char *, E>> names, bool flags)
    {
        static_assert(std::is_enum_v<E> || std::is_integral_v<E>, "OverlayUi::ControlTypeBuilder_t: an Enum or Flags member must be an enumeration or an integer");
        std::vector<std::pair<std::string, int64_t>> table;
        for (const auto &entry : names)
            table.emplace_back(entry.first, static_cast<int64_t>(entry.second));

        const E initial = flags || names.size() == 0 ? E{} : names.begin()->second;
        auto remake     = [member, table, flags](E value) -> std::shared_ptr<const Details::PropertyAccessor_t>
        { return std::make_shared<Details::NamedAccessor_t<C, E>>(member, value, table, flags); };
        PropertyInfo_t &info = _Core.Add(name, std::move(table), flags ? PropertyType_e::Flags : PropertyType_e::Enum, remake(initial));
        return PropertyDeclaration_t<C, E>(info, remake);
    }

    Details::TypeBuilderCore_t &_Core;
};

// Control type name -> type. The library registers its controls ("Window", "StackPanel", "Text", ...) unless told not to; the host adds its own.
// UI queue only. Not copyable.
class ControlRegistry_t
{
  public:
    explicit ControlRegistry_t(bool registerBuiltIns = true);
    ~ControlRegistry_t();

    ControlRegistry_t(const ControlRegistry_t &)            = delete;
    ControlRegistry_t &operator=(const ControlRegistry_t &) = delete;

    // Registers C (default constructible, derived from Control_t, with `static void Declare(ControlTypeBuilder_t<C> &)`) under `name`. Returns false,
    // registers nothing and logs the reason when the name is not an identifier or is taken, or when the table is invalid (a property name repeated or
    // not an identifier).
    template <typename C>
    bool Register(std::string_view name)
    {
        static_assert(std::is_base_of_v<Control_t, C>, "OverlayUi::ControlRegistry_t::Register<C>: C must derive from Control_t");
        Details::TypeBuilderCore_t core(std::string(name), []() -> std::unique_ptr<Control_t> { return std::make_unique<C>(); });
        Details::DeclareBaseProperties(core);
        ControlTypeBuilder_t<C> builder(core);
        C::Declare(builder);
        return Register(core.Finish(), core.Error());
    }

    // Removes a type. The views already loaded keep it alive. False when absent.
    bool Unregister(std::string_view name);

    // The type registered under `name`, or null.
    std::shared_ptr<const ControlType_t> Find(std::string_view name) const;

    // The registered names, in registration order.
    std::vector<std::string> Names() const;

    // The schema of the controls for the tools (DescribeControls): {"Controls":[<ControlType_t::Describe()>, ...]}, in registration order.
    std::string Describe() const;

  private:
    bool Register(std::shared_ptr<const ControlType_t> type, const std::string &declarationError);

    std::vector<std::shared_ptr<const ControlType_t>> _Types;
};

} // namespace OverlayUi
