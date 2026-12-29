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

#include <OverlayUi/Collection.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/Value.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// ViewModels
// ----------
// A ViewModel_t is a registry of named members, read and written through accessors: properties (a value that can be read, and written unless it is
// read-only) and commands. There is no change notification: the UI reads its bindings again on every frame.
//
// A developer declares the members, usually in the constructor of a class derived from ViewModel_t (or of a class that holds a ViewModel_t):
//
//     Property("IsVisible", &_IsVisible);                      // a variable: read and write
//     Property("Summary", [this] { return _Summary(); });      // computed: read only
//     Property("Volume", [this] { return _Volume; }, [this](int value) { _SetVolume(value); });
//     Command("Equip", [this](const Value_t &id) { ... }, [this](const Value_t &id) { return CanEquip(id); });
//     List("Items", &_Items, createViewModel, key);             // a std::vector or std::map of the host (Collection.h)
//     Child("Settings", &_Settings);                           // a nested ViewModel
//
// A binding reaches the members of nested ViewModels and the elements of lists with a path ("Settings.Volume", "Items[3].Title"): see Path.h.
//
// Threads
// -------
// Declaring members does not need the queue (constructors). Everything else (Get, Set, Invoke, Describe, the registry) only runs in the UI queue, which
// is asserted in Debug through AssertInAnyUiQueue(). A ViewModel is not thread safe: another thread posts a task that calls it.
//
// Errors
// ------
// Errors are values: Status_e. Nothing is thrown to the caller. An exception thrown by the code of the host (getter, setter, command, predicate) is
// caught, reported with ReportUiError() (so it reaches the error callback of the queue) and gives Status_e::Failed (or "false" for a predicate).
// The code that a bound control calls on every frame is reported once, until it succeeds again: a getter (see Get) and a predicate (see
// Command_t::CanExecute). The other code (setter, command) runs on a user action and is reported each time it throws.
//
// Names
// -----
// A member name is an identifier: ASCII letters, digits and '_', not starting with a digit; bytes above 0x7f (UTF-8) are accepted. It can therefore
// be used in a binding path ("A.B", "List[3].Title") without ambiguity. Names are case sensitive and unique in a ViewModel (a property and a command
// cannot share one).

namespace OverlayUi
{

// The outcome of an operation on a ViewModel.
enum class Status_e
{
    Ok,
    Unknown,       // No such member (or, for Invoke, the member is not a command).
    ReadOnly,      // Set on a member that cannot be written (computed property, command, list, ViewModel).
    TypeMismatch,  // The value cannot be converted to the type of the property (see Value_t). The property is unchanged.
    NotExecutable, // Invoke on a command whose predicate refuses the parameter. The command did not run.
    Failed,        // The code of the host threw. The exception was reported.
};

// "Ok", "Unknown", "ReadOnly", "TypeMismatch", "NotExecutable", "Failed". Never null.
const char *ToString(Status_e status) noexcept;

struct GetResult_t
{
    Status_e Status = Status_e::Unknown;
    Value_t Value; // Null unless Status is Ok. Borrowed values follow the rules of Value_t.

    bool Ok() const { return Status == Status_e::Ok; }
};

// A command of a ViewModel: an action and an optional predicate, both taking the parameter that the view gives (Null when it gives none).
// Owned by its ViewModel; a Value_t of type Command borrows it. Copyable, for hosts that want a command outside of a ViewModel.
class Command_t
{
  public:
    using Execute_t    = std::function<void(const Value_t &)>;
    using CanExecute_t = std::function<bool(const Value_t &)>;

    // `canExecute` may be empty: the command can always run.
    Command_t(std::string name, Execute_t execute, CanExecute_t canExecute = {});

    const std::string &Name() const { return _Name; }
    bool HasCanExecute() const { return static_cast<bool>(_CanExecute); }

    // True when there is no predicate or when it accepts `parameter`. A predicate that throws counts as "no" and is reported the first time, then not
    // again until it answers without throwing: a button asks on every frame, and the log must not fill at the frame rate. The state is the command's,
    // not the parameter's.
    bool CanExecute(const Value_t &parameter) const;

    // Ok after the action ran; NotExecutable (the action did not run) when the predicate refuses; Failed when the predicate or the action threw.
    Status_e Execute(const Value_t &parameter) const;

  private:
    std::string _Name;
    Execute_t _Execute;
    CanExecute_t _CanExecute;
    // The predicate threw and it was reported: not reported again until it answers (see CanExecute).
    mutable bool _CanExecuteFailing = false;
};

enum class MemberKind_e
{
    Property,
    Command,
};

// Describes a member, for tools and tests.
struct MemberInfo_t
{
    std::string Name;
    MemberKind_e Kind = MemberKind_e::Property;
    // The type of a property (Null for a "dynamic" one, whose getter returns a Value_t and which can return any type); Command for a command.
    ValueType_e Type = ValueType_e::Null;
    // True for a property without setter, and for a command.
    bool ReadOnly = true;
    // For a command: has a predicate.
    bool HasCanExecute = false;
    std::vector<MemberInfo_t> ElementMembers;
};

namespace Details
{

// What a property can hold, by C++ type.
template <typename T>
inline constexpr bool IsPropertyVariable_v = std::is_same_v<T, bool> || (std::is_integral_v<T> && !std::is_same_v<T, bool>) || std::is_floating_point_v<T> ||
                                             std::is_same_v<T, std::string> || std::is_same_v<T, ImageRef_t>;

// The C++ type a property getter returns, as the type of the property.
template <typename R>
inline constexpr bool IsStringLike_v = std::is_convertible_v<R, std::string_view> && !std::is_same_v<R, Value_t>;

template <typename R>
constexpr ValueType_e ValueTypeOf()
{
    if constexpr (std::is_same_v<R, Value_t>)
        return ValueType_e::Null;
    else if constexpr (std::is_same_v<R, bool>)
        return ValueType_e::Bool;
    else if constexpr (std::is_integral_v<R>)
        return ValueType_e::Int;
    else if constexpr (std::is_floating_point_v<R>)
        return ValueType_e::Double;
    else if constexpr (std::is_same_v<R, ImageRef_t>)
        return ValueType_e::Image;
    else if constexpr (IsStringLike_v<R>)
        return ValueType_e::String;
    else
    {
        static_assert(!sizeof(R *), "OverlayUi::ViewModel_t::Property: the getter must return a bool, an integer, a floating point number, a string, an ImageRef_t or a Value_t");
        return ValueType_e::Null;
    }
}

// The C++ type the setter of a property receives (what the value written is converted to).
template <typename R>
using StoredType_t = std::conditional_t<IsStringLike_v<R>, std::string, R>;

// Converts a value written to a property to the C++ type of the property. Empty when the value is incompatible (see the rules of Value_t) or does not fit
// in the type (an integer outside the range of `T`, a number too large for a float).
template <typename T>
std::optional<T> ConvertFromValue(const Value_t &value)
{
    if constexpr (std::is_same_v<T, Value_t>)
    {
        return value;
    }
    else if constexpr (std::is_same_v<T, bool>)
    {
        return value.TryAsBool();
    }
    else if constexpr (std::is_integral_v<T>)
    {
        const std::optional<int64_t> integer = value.TryAsInt();
        if (!integer)
            return std::nullopt;

        if constexpr (std::is_unsigned_v<T>)
        {
            if (*integer < 0 || static_cast<uint64_t>(*integer) > static_cast<uint64_t>((std::numeric_limits<T>::max)()))
                return std::nullopt;
        }
        else
        {
            if (*integer < static_cast<int64_t>((std::numeric_limits<T>::min)()) || *integer > static_cast<int64_t>((std::numeric_limits<T>::max)()))
                return std::nullopt;
        }
        return static_cast<T>(*integer);
    }
    else if constexpr (std::is_floating_point_v<T>)
    {
        const std::optional<double> number = value.TryAsDouble();
        if (!number)
            return std::nullopt;

        if (std::isfinite(*number) && std::fabs(*number) > static_cast<double>((std::numeric_limits<T>::max)()))
            return std::nullopt;
        return static_cast<T>(*number);
    }
    else if constexpr (std::is_same_v<T, std::string>)
    {
        return value.TryAsString();
    }
    else
    {
        static_assert(std::is_same_v<T, ImageRef_t>);
        if (value.Type() != ValueType_e::Image)
            return std::nullopt;
        return value.AsImage();
    }
}

// Adapts the callable of a command: it may take the parameter or nothing.
template <typename F>
Command_t::Execute_t MakeExecute(F &&function)
{
    using Function_t = std::decay_t<F>;
    if constexpr (std::is_invocable_v<Function_t &, const Value_t &>)
        return [function = Function_t(std::forward<F>(function))](const Value_t &parameter) mutable { function(parameter); };
    else
    {
        static_assert(std::is_invocable_v<Function_t &>, "OverlayUi::ViewModel_t::Command: the function must be callable with a `const Value_t &` or with nothing");
        return [function = Function_t(std::forward<F>(function))](const Value_t &) mutable { function(); };
    }
}

template <typename F>
Command_t::CanExecute_t MakeCanExecute(F &&function)
{
    using Function_t = std::decay_t<F>;
    if constexpr (std::is_invocable_r_v<bool, Function_t &, const Value_t &>)
        return [function = Function_t(std::forward<F>(function))](const Value_t &parameter) mutable -> bool { return function(parameter); };
    else
    {
        static_assert(std::is_invocable_r_v<bool, Function_t &>, "OverlayUi::ViewModel_t::Command: the predicate must return a bool and take a `const Value_t &` or nothing");
        return [function = Function_t(std::forward<F>(function))](const Value_t &) mutable -> bool { return function(); };
    }
}

} // namespace Details

class ViewModel_t
{
  public:
    using Getter_t = std::function<Value_t()>;
    // Converts and applies the value. Returns Ok, or TypeMismatch when the value is not compatible. May throw: ViewModel_t::Set catches.
    using Setter_t = std::function<Status_e(const Value_t &)>;

    ViewModel_t();
    virtual ~ViewModel_t();

    // Not copyable and not movable: the members of a ViewModel point to variables of the object that declares them, and a Value_t borrows the ViewModel.
    ViewModel_t(const ViewModel_t &)            = delete;
    ViewModel_t &operator=(const ViewModel_t &) = delete;

    // ----- Declaration ---------------------------------------------------------------------------------------------------------------
    // Each function returns false, declares nothing and logs the reason when the name is not a valid identifier or is already used.
    // A declared member cannot be removed.

    // A variable: bool, any integer type, float, double, std::string or ImageRef_t. Read and written directly; a pointer to const gives a read-only
    // property. The variable must outlive the ViewModel (usually a member of the same class). Writing an integer that does not fit in the variable
    // is a TypeMismatch.
    template <typename T, std::enable_if_t<Details::IsPropertyVariable_v<std::remove_const_t<T>>, int> = 0>
    bool Property(std::string_view name, T *variable)
    {
        using Value_type         = std::remove_const_t<T>;
        constexpr bool kReadOnly = std::is_const_v<T>;

        Getter_t getter = [variable]() -> Value_t { return Value_t(*variable); };
        Setter_t setter;
        if constexpr (!kReadOnly)
        {
            setter = [variable](const Value_t &value) -> Status_e
            {
                std::optional<Value_type> converted = Details::ConvertFromValue<Value_type>(value);
                if (!converted)
                    return Status_e::TypeMismatch;
                *variable = std::move(*converted);
                return Status_e::Ok;
            };
        }
        return AddProperty(name, Details::ValueTypeOf<Value_type>(), std::move(getter), std::move(setter));
    }

    // A computed, read-only property. The getter returns a bool, an integer, a floating point number, a string (std::string, std::string_view, const char *),
    // an ImageRef_t or a Value_t (a "dynamic" property, whose type is only known when read). The result is copied, so a view or a pointer to something
    // temporary is fine.
    template <typename G, std::enable_if_t<std::is_invocable_v<std::decay_t<G> &>, int> = 0>
    bool Property(std::string_view name, G &&getter)
    {
        using Result_t = std::decay_t<std::invoke_result_t<std::decay_t<G> &>>;
        return AddProperty(name, Details::ValueTypeOf<Result_t>(), _MakeGetter(std::forward<G>(getter)), Setter_t());
    }

    // A computed property with a setter. The setter receives the value converted to the type the getter returns (a std::string for any string type, the
    // Value_t itself for a dynamic property); it is not called when the conversion fails (TypeMismatch).
    template <typename G, typename S, std::enable_if_t<std::is_invocable_v<std::decay_t<G> &>, int> = 0>
    bool Property(std::string_view name, G &&getter, S &&setter)
    {
        using Result_t     = std::decay_t<std::invoke_result_t<std::decay_t<G> &>>;
        using Stored_t     = Details::StoredType_t<Result_t>;
        using UserSetter_t = std::decay_t<S>;
        static_assert(std::is_invocable_v<UserSetter_t &, Stored_t>, "OverlayUi::ViewModel_t::Property: the setter must be callable with the type the getter returns");

        return AddProperty(
            name,
            Details::ValueTypeOf<Result_t>(),
            _MakeGetter(std::forward<G>(getter)),
            ViewModel_t::Setter_t(
                [setter = UserSetter_t(std::forward<S>(setter))](const Value_t &value) mutable -> Status_e
                {
                    std::optional<Stored_t> converted = Details::ConvertFromValue<Stored_t>(value);
                    if (!converted)
                        return Status_e::TypeMismatch;
                    setter(std::move(*converted));
                    return Status_e::Ok;
                }));
    }

    // A command. `execute` is callable with a `const Value_t &` (the parameter) or with nothing; `canExecute`, optional, returns a bool and takes the
    // same. A command the predicate refuses is not run (Invoke returns NotExecutable).
    template <typename F>
    bool Command(std::string_view name, F &&execute)
    {
        return AddCommand(name, Details::MakeExecute(std::forward<F>(execute)), Command_t::CanExecute_t());
    }

    template <typename F, typename C>
    bool Command(std::string_view name, F &&execute, C &&canExecute)
    {
        return AddCommand(name, Details::MakeExecute(std::forward<F>(execute)), Details::MakeCanExecute(std::forward<C>(canExecute)));
    }

    // ----- Lists --------------------------------------------------------------------------------------------------------------------
    // A list is a read-only property of type List: `Get` gives a Value_t of type List, whose elements are read with IList_t (Value.h) or with a path
    // ("Items[3].Title", "Items.Count", see Path.h). The container must outlive the ViewModel (usually a member of the same class). The elements and
    // the rules of the ViewModels of the elements are documented in Collection.h. Each function returns false, declares nothing and logs the reason when
    // the name is invalid or used, or when the container is null.

    // A std::vector (or std::deque, std::array...) of bool, integers, floating point numbers, std::string or ImageRef_t: the elements are the values; the
    // key of an element is its index.
    template <typename C, std::enable_if_t<Details::IsSequence_v<C> && Details::IsScalarValue_v<Details::SequenceElement_t<C>>, int> = 0>
    bool List(std::string_view name, C *container)
    {
        if (container == nullptr)
            return _RejectNullContainer(name);
        return List(name, std::make_shared<Details::SequenceList_t<C, Details::NoCreate_t, Details::IndexKey_t>>(container, Details::NoCreate_t{}, Details::IndexKey_t{}));
    }

    // A sequence of objects. `create(Element &)` gives the ViewModel of an element (a std::unique_ptr or std::shared_ptr) or a scalar; `key(const Element &)`
    // gives its stable key (an integer or a string), required when `create` gives ViewModels.
    template <typename C, typename Create, typename Key, std::enable_if_t<Details::IsSequence_v<C>, int> = 0>
    bool List(std::string_view name, C *container, Create &&create, Key &&key)
    {
        if (container == nullptr)
            return _RejectNullContainer(name);
        return List(name, std::make_shared<Details::SequenceList_t<C, std::decay_t<Create>, std::decay_t<Key>>>(container, std::forward<Create>(create), std::forward<Key>(key)));
    }

    template <typename C, typename Create, typename Key, std::enable_if_t<Details::IsSequence_v<C>, int> = 0>
    bool List(std::string_view name, C *container, Create &&create, Key &&key, const ViewModel_t &prototype)
    {
        return List(name, container, std::forward<Create>(create), std::forward<Key>(key)) && SetMemberSchema(name, prototype);
    }

    // A sequence of scalars computed from objects (no key: the key is the index).
    template <typename C, typename Create, std::enable_if_t<Details::IsSequence_v<C>, int> = 0>
    bool List(std::string_view name, C *container, Create &&project)
    {
        if (container == nullptr)
            return _RejectNullContainer(name);
        return List(name, std::make_shared<Details::SequenceList_t<C, std::decay_t<Create>, Details::IndexKey_t>>(container, std::forward<Create>(project), Details::IndexKey_t{}));
    }

    // A std::map of scalars. The key of an element is the key of the map (an integer or a std::string).
    template <typename M, std::enable_if_t<Details::IsMap_v<M>, int> = 0>
    bool List(std::string_view name, M *container)
    {
        if (container == nullptr)
            return _RejectNullContainer(name);
        return List(name, std::make_shared<Details::MapList_t<M, Details::NoCreate_t>>(container, Details::NoCreate_t{}));
    }

    // A std::map of objects. `create(const Key &, Element &)` gives the ViewModel of an element (or a scalar).
    template <typename M, typename Create, std::enable_if_t<Details::IsMap_v<M>, int> = 0>
    bool List(std::string_view name, M *container, Create &&create)
    {
        if (container == nullptr)
            return _RejectNullContainer(name);
        return List(name, std::make_shared<Details::MapList_t<M, std::decay_t<Create>>>(container, std::forward<Create>(create)));
    }

    // A list implemented by the host. Borrowed: it must outlive the ViewModel.
    bool List(std::string_view name, const IList_t *list);

    // A list implemented by the host, kept alive by the ViewModel.
    bool List(std::string_view name, std::shared_ptr<const IList_t> list);
    bool List(std::string_view name, std::shared_ptr<const IList_t> list, const ViewModel_t &prototype) { return List(name, std::move(list)) && SetMemberSchema(name, prototype); }

    // ----- Nested ViewModels -------------------------------------------------------------------------------------------------------------
    // A read-only property of type ViewModel, reached by a path ("Settings.Volume"). Refused (false, logged) for a null ViewModel and for the ViewModel
    // itself.

    // Borrowed: the nested ViewModel must outlive this one (usually a member of the same class).
    bool Child(std::string_view name, ViewModel_t *viewModel);

    // Kept alive by this ViewModel.
    bool Child(std::string_view name, std::shared_ptr<ViewModel_t> viewModel);

    // A nested ViewModel that is computed, possibly null (nothing selected): `Child("Selected", [this] { return _Selected.get(); })`. The getter returns a
    // `ViewModel_t *` (or a pointer of a derived class) that the owner keeps alive. A path that goes through a null child fails with PathStatus_e::NullValue.
    template <typename G, std::enable_if_t<std::is_invocable_v<std::decay_t<G> &> && std::is_convertible_v<std::invoke_result_t<std::decay_t<G> &>, ViewModel_t *>, int> = 0>
    bool Child(std::string_view name, G &&getter)
    {
        return AddProperty(
            name,
            ValueType_e::ViewModel,
            [function = std::decay_t<G>(std::forward<G>(getter))]() mutable -> Value_t { return Value_t::FromViewModel(function()); },
            Setter_t());
    }

    template <typename G, std::enable_if_t<std::is_invocable_v<std::decay_t<G> &> && std::is_convertible_v<std::invoke_result_t<std::decay_t<G> &>, ViewModel_t *>, int> = 0>
    bool Child(std::string_view name, G &&getter, const ViewModel_t &prototype)
    {
        return Child(name, std::forward<G>(getter)) && SetMemberSchema(name, prototype);
    }

    // Low level declaration, for what the templates above do not cover (a List or a ViewModel property, for example). `type` is the type the property
    // returns (Null for "any"). An empty `setter` makes the property read-only.
    bool AddProperty(std::string_view name, ValueType_e type, Getter_t getter, Setter_t setter);
    bool AddCommand(std::string_view name, Command_t::Execute_t execute, Command_t::CanExecute_t canExecute = {});

    // ----- Access (UI queue) ---------------------------------------------------------------------------------------------------------

    // Reads a property. The name of a command gives the command as a value (type Command), so that a button can bind to it.
    // Unknown: no such member. Failed: the getter threw (the value is null). A getter that throws is reported (`getter "Name": <exception>`) the first
    // time only, then not again until it returns a value: a bound property is read on every frame, and the log must not fill at the frame rate.
    GetResult_t Get(std::string_view name) const;

    // Writes a property. Unknown, ReadOnly (computed property without setter, command), TypeMismatch (value incompatible, property unchanged), Failed
    // (the setter threw: the property may be partly changed, the exception is reported).
    Status_e Set(std::string_view name, const Value_t &value);

    // Runs a command. Unknown: no such command (a property is not a command). NotExecutable: the predicate refuses the parameter, nothing ran.
    // Failed: the predicate or the action threw (reported); the action did nothing more than it did before throwing.
    Status_e Invoke(std::string_view name, const Value_t &parameter = {});

    // The members, in declaration order.
    std::vector<MemberInfo_t> Members() const;
    // Copies a prototype's declaration for a list element or nullable child.
    bool SetMemberSchema(std::string_view name, const ViewModel_t &prototype);

    // The description of the members as JSON, for documentation and tools: stable (declaration order, fixed key order), compact, UTF-8.
    //   {"Properties":[{"Name":"IsVisible","Type":"Bool","ReadOnly":false}, ...],"Commands":[{"Name":"Equip","HasCanExecute":true}, ...]}
    // "Type" is the name of a ValueType_e, or "Any" for a dynamic property.
    std::string Describe() const;

  private:
    bool _RejectNullContainer(std::string_view name);

    template <typename G>
    static Getter_t _MakeGetter(G &&getter)
    {
        return [function = std::decay_t<G>(std::forward<G>(getter))]() mutable -> Value_t { return Value_t(function()); };
    }

    struct Impl_t;
    std::unique_ptr<Impl_t> _Impl;
};

// Named root ViewModels. Does not keep them alive: it holds a std::weak_ptr, and a ViewModel that was destroyed is seen as absent.
// UI queue only. Not copyable.
class ViewModelRegistry_t
{
  public:
    ViewModelRegistry_t();
    ~ViewModelRegistry_t();

    ViewModelRegistry_t(const ViewModelRegistry_t &)            = delete;
    ViewModelRegistry_t &operator=(const ViewModelRegistry_t &) = delete;

    // Registers `viewModel` under `name`. Returns false, and registers nothing, for an invalid name (same rule as the members), a null ViewModel, or a
    // name that already designates a ViewModel that is still alive (Unregister it first). The name of a destroyed ViewModel can be reused.
    bool Register(std::string_view name, const std::shared_ptr<ViewModel_t> &viewModel);

    // Returns false when no ViewModel (alive or not) is registered under `name`.
    bool Unregister(std::string_view name);

    // The ViewModel registered under `name`, or null when there is none or when it was destroyed. The returned pointer keeps it alive for as long as
    // the caller holds it; do not keep it longer than the frame.
    std::shared_ptr<ViewModel_t> Find(std::string_view name) const;

    // The names of the ViewModels that are alive, in registration order.
    std::vector<std::string> Names() const;

    // JSON: {"ViewModels":[{"Name":"Inventory","Properties":[...],"Commands":[...]}, ...]} with the objects of ViewModel_t::Describe(), for the ViewModels
    // that are alive, in registration order.
    std::string Describe() const;

  private:
    struct Entry_t
    {
        std::string Name;
        std::weak_ptr<ViewModel_t> ViewModel;
    };

    void _RemoveExpired();

    std::vector<Entry_t> _Entries;
};

} // namespace OverlayUi
