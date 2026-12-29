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

#include <OverlayUi/UiQueue.h>
#include <OverlayUi/Value.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// Lists
// -----
// A list is an IList_t (see Value.h): a count, the element at an index, and the *stable key* of that element. These are the adapters that expose the
// containers of the host. A developer does not name them: `ViewModel_t::List("Name", &container, ...)` (ViewModel.h) builds one and declares the property.
//
//     std::vector<Item_t> _Items;
//     std::map<std::string, Player_t> _Players;
//     std::vector<std::string> _Lines;
//
//     List("Items", &_Items,
//          [](Item_t &item) { return std::make_unique<ItemViewModel_t>(item); },                 // the ViewModel of an element
//          [](const Item_t &item) { return item.Id; });                                          // its stable key
//     List("Players", &_Players, [](const std::string &key, Player_t &item) { return std::make_unique<PlayerViewModel_t>(item); });  // the key is the map's
//     List("Lines", &_Lines);                                                                     // scalars: the elements are the values
//
// Elements
// --------
// - A container of bool, integers, floating point numbers, std::string or ImageRef_t exposes its elements as the values themselves.
// - Otherwise the *adapter* gives, for an element, either a ViewModel (a `std::unique_ptr` or `std::shared_ptr` of a class derived from ViewModel_t) or a
//   scalar (a "projection": `[](const Item_t &item) { return item.Name; }`).
// - The ViewModel of an element is typically a class whose members point into the element (`Property("Title", &item.Title)`), which is why the adapter
//   receives the element by reference (const when the container is const).
//
// Element ViewModels
// ------------------
// The list creates the ViewModel of an element when it is first asked for (At), and keeps it, so that reading `Items[3].Title` every frame creates and
// allocates nothing. It creates it again when the element is no longer the one it was made for: when its address changed (a std::vector that
// reallocated or shifted its elements) or when its key changed (an element was inserted or erased before it). It drops the ViewModels of elements that
// are gone when Count() is called. Consequences, all of which come from the rule "a borrowed value is only valid for the task or frame that produced it":
//  - the ViewModel pointer returned by At() is valid until the container is modified. Read it again (At) after any change; never store it;
//  - the destructor of an element ViewModel must not touch the element (it may already be destroyed or moved);
//  - Count() is where a list resynchronizes: call it before At() and KeyAt() when you iterate (every consumer of this library does).
//
// Stable keys
// -----------
// The key of an element is an Int or a String that identifies the element and does not change when other elements are inserted or erased. A std::vector
// needs the adapter to provide it (an id of the element); the key of a std::map element is the map's key (an integer or a std::string). The key of
// an element of a scalar container is its index, as a scalar has no identity. Keys must be unique in a list. The functions that provide keys should
// return an integer, a std::string_view, a `const std::string &` or a `const char *`: only a function returning a std::string by value allocates.
// `ListKeyLess_t` orders keys (Int before String), for a std::map of template instances.
//
// Thread and errors
// -----------------
// Everything runs in the UI queue (asserted in Debug). An exception thrown by the adapter or key functions is reported (ReportUiError) and the element reads
// as a null value. A list is read on every frame, so the exception is reported the first time for an element (and a kind of call: adapter, key), then not
// again until that element is read without failure.
//
// Cost
// ----
// A sequence gives its elements in constant time. A std::map gives the element at an index by walking from the beginning: `At(i)` costs O(i), so a loop over
// every element of a large map costs O(n^2); show large collections with a std::vector or limit what is drawn.

namespace OverlayUi
{

class ViewModel_t;

// Orders the keys returned by IList_t::KeyAt(): an Int is less than a String; two Ints compare as numbers, two Strings byte by byte. Any other
// value is not a key and is ordered, as equal, after all the keys.
struct ListKeyLess_t
{
    bool operator()(const Value_t &left, const Value_t &right) const;
};

namespace Details
{

// ----- What a container is ---------------------------------------------------------------------------------------------------------

template <typename T>
inline constexpr bool IsScalarValue_v =
    std::is_same_v<T, bool> || std::is_integral_v<T> || std::is_floating_point_v<T> || std::is_same_v<T, std::string> || std::is_same_v<T, ImageRef_t>;

template <typename C, typename = void>
struct IsMapLike : std::false_type
{
};

template <typename C>
struct IsMapLike<C, std::void_t<typename C::key_type, typename C::mapped_type, typename C::key_compare>> : std::true_type
{
};

template <typename C, typename = void>
struct IsSequenceLike : std::false_type
{
};

// An indexable container with a size, whose elements are lvalues (not a std::vector<bool>) and that is not a map nor a string.
template <typename C>
struct IsSequenceLike<C, std::void_t<decltype(std::declval<C &>().size()), decltype(std::declval<C &>()[std::size_t{}])>>
    : std::bool_constant<!IsMapLike<C>::value && !std::is_same_v<std::remove_const_t<C>, std::string> && std::is_lvalue_reference_v<decltype(std::declval<C &>()[std::size_t{}])>>
{
};

template <typename C>
inline constexpr bool IsMap_v = IsMapLike<std::remove_const_t<C>>::value;

template <typename C>
inline constexpr bool IsSequence_v = IsSequenceLike<C>::value;

template <typename C, typename = void>
struct SequenceElement
{
};

template <typename C>
struct SequenceElement<C, std::enable_if_t<IsSequence_v<C>>>
{
    using type = std::remove_const_t<std::remove_reference_t<decltype(std::declval<C &>()[std::size_t{}])>>;
};

template <typename C>
using SequenceElement_t = typename SequenceElement<C>::type;

// ----- Keys --------------------------------------------------------------------------------------------------------------------------

template <typename R>
inline constexpr bool IsIntKey_v = std::is_integral_v<std::decay_t<R>> && !std::is_same_v<std::decay_t<R>, bool>;

template <typename R>
inline constexpr bool IsStringKey_v = !IsIntKey_v<R> && std::is_convertible_v<const std::decay_t<R> &, std::string_view>;

template <typename R>
inline constexpr bool IsKey_v = IsIntKey_v<R> || IsStringKey_v<R>;

// The key of an element as a Value_t.
template <typename R>
Value_t KeyToValue(const R &key)
{
    static_assert(IsKey_v<R>, "OverlayUi list: a key must be an integer or a string (std::string, std::string_view, const char *)");
    if constexpr (IsIntKey_v<R>)
        return Value_t(key);
    else
        return Value_t(std::string_view(key));
}

// A key kept by a list to recognize an element it already made a ViewModel for.
class ListKey_t
{
  public:
    // Compares without allocating (unless `key` is a temporary std::string, which the caller built).
    template <typename R>
    bool Equals(const R &key) const
    {
        static_assert(IsKey_v<R>, "OverlayUi list: a key must be an integer or a string (std::string, std::string_view, const char *)");
        if constexpr (IsIntKey_v<R>)
            return !_IsString && _Int == Value_t(key).AsInt();
        else
            return _IsString && std::string_view(_String) == std::string_view(key);
    }

    template <typename R>
    void Assign(const R &key)
    {
        static_assert(IsKey_v<R>, "OverlayUi list: a key must be an integer or a string (std::string, std::string_view, const char *)");
        if constexpr (IsIntKey_v<R>)
        {
            _IsString = false;
            _Int      = Value_t(key).AsInt();
            _String.clear();
        }
        else
        {
            _IsString = true;
            _Int      = 0;
            _String.assign(std::string_view(key));
        }
    }

  private:
    bool _IsString = false;
    int64_t _Int   = 0;
    std::string _String;
};

// Tags: the list of scalars has no function to create an element (the element is the value) and uses the index as key.
struct NoCreate_t
{
};

struct IndexKey_t
{
};

// What an adapter returns for an element (void for the list of scalars, which has no adapter), and whether it is a ViewModel.
template <typename Create, typename... Args>
struct CreateResultOf
{
    using type = std::invoke_result_t<Create &, Args...>;
};

template <typename... Args>
struct CreateResultOf<NoCreate_t, Args...>
{
    using type = void;
};

template <typename R>
inline constexpr bool CreatesViewModel_v = std::is_convertible_v<R, std::shared_ptr<ViewModel_t>>;

// The ViewModel and the key a list remembers for an element.
struct ElementSlot_t
{
    ListKey_t Key;
    const void *Address = nullptr;
    std::shared_ptr<ViewModel_t> ViewModel;
};

// ----- A sequence: std::vector, std::deque, std::array... ----------------------------------------------------------------------------

template <typename Container, typename Create, typename Key>
class SequenceList_t final : public IList_t
{
    using Element_t = std::remove_reference_t<decltype(std::declval<Container &>()[std::size_t{}])>; // const when the container is const

    static constexpr bool kScalarElements = std::is_same_v<Create, NoCreate_t>;
    static constexpr bool kIndexKey       = std::is_same_v<Key, IndexKey_t>;

    using CreateResult_t = typename CreateResultOf<Create, Element_t &>::type;

    static constexpr bool kCreatesViewModels = CreatesViewModel_v<CreateResult_t>;

    static_assert(
        !kScalarElements || IsScalarValue_v<std::remove_const_t<Element_t>>,
        "OverlayUi::ViewModel_t::List: without an adapter, the elements must be bool, integers, floating point numbers, std::string or ImageRef_t");
    static_assert(!kCreatesViewModels || !kIndexKey, "OverlayUi::ViewModel_t::List: a list of ViewModels needs a function that gives the stable key of an element");

  public:
    SequenceList_t(Container *container, Create create, Key key)
        : _Container(container)
        , _Create(std::move(create))
        , _Key(std::move(key))
    {
    }

    size_t Count() const override
    {
        AssertInAnyUiQueue();

        const size_t count = _Container->size();
        if constexpr (kCreatesViewModels)
        {
            // The elements that are gone: drop their ViewModels (the destructors must not touch the elements).
            if (_Slots.size() > count)
                _Slots.erase(_Slots.begin() + static_cast<std::ptrdiff_t>(count), _Slots.end());
        }
        if (_Reported.size() > count)
            _Reported.resize(count);
        return count;
    }

    Value_t At(size_t index) const override
    {
        AssertInAnyUiQueue();

        if (index >= _Container->size())
            return Value_t();

        Element_t &item = (*_Container)[index];
        if constexpr (kScalarElements)
        {
            return Value_t(item);
        }
        else
        {
            uint8_t stage = kKeyFailed;
            try
            {
                if constexpr (kCreatesViewModels)
                {
                    if (_Slots.size() <= index)
                        _Slots.resize((std::max)(index + 1, _Container->size()));

                    ElementSlot_t &slot = _Slots[index];
                    const void *address = std::addressof(item);
                    if (slot.ViewModel == nullptr || slot.Address != address || !slot.Key.Equals(_Key(std::as_const(item))))
                    {
                        // The element is not the one this slot was made for. Drop first: a destructor must not see a half-updated slot.
                        slot.ViewModel.reset();
                        slot.Address = address;
                        slot.Key.Assign(_Key(std::as_const(item)));
                        stage          = kCreateFailed;
                        slot.ViewModel = _Create(item);
                    }
                    _Recovered(index, kCreateFailed | kKeyFailed);
                    return Value_t::FromViewModel(slot.ViewModel.get());
                }
                else
                {
                    static_assert(
                        std::is_constructible_v<Value_t, CreateResult_t>,
                        "OverlayUi::ViewModel_t::List: the adapter must return a std::unique_ptr or std::shared_ptr of a ViewModel, or a scalar");
                    stage         = kCreateFailed;
                    Value_t value = Value_t(_Create(item));
                    _Recovered(index, kCreateFailed);
                    return value;
                }
            }
            catch (...)
            {
                if (_FirstFailure(index, stage))
                    Details::ReportCurrentUiException();
                return Value_t();
            }
        }
    }

    Value_t KeyAt(size_t index) const override
    {
        AssertInAnyUiQueue();

        if (index >= _Container->size())
            return Value_t();

        if constexpr (kIndexKey)
        {
            return Value_t(index);
        }
        else
        {
            try
            {
                Value_t key = KeyToValue(_Key(std::as_const((*_Container)[index])));
                _Recovered(index, kKeyFailed);
                return key;
            }
            catch (...)
            {
                if (_FirstFailure(index, kKeyFailed))
                    Details::ReportCurrentUiException();
                return Value_t();
            }
        }
    }

  private:
    static constexpr uint8_t kCreateFailed = 1; // What failed for an element, to report it once.
    static constexpr uint8_t kKeyFailed    = 2;

    // True the first time `what` fails for the element at `index` since it was last read without failure.
    bool _FirstFailure(size_t index, uint8_t what) const
    {
        if (_Reported.size() <= index)
            _Reported.resize(index + 1, uint8_t{0});
        if ((_Reported[index] & what) != 0)
            return false;
        _Reported[index] = static_cast<uint8_t>(_Reported[index] | what);
        return true;
    }

    // `what` worked for the element at `index`: it is reported again if it fails again.
    void _Recovered(size_t index, uint8_t what) const
    {
        if (index < _Reported.size())
            _Reported[index] = static_cast<uint8_t>(_Reported[index] & ~what);
    }

    Container *_Container;
    mutable Create _Create;
    mutable Key _Key;
    mutable std::vector<ElementSlot_t> _Slots; // By index; only used when the elements are ViewModels.
    mutable std::vector<uint8_t> _Reported;    // By index: kCreateFailed | kKeyFailed for what failed and was reported. Only grows when the host's code throws.
};

// ----- A std::map ----------------------------------------------------------------------------------------------------------------------

template <typename Map, typename Create>
class MapList_t final : public IList_t
{
    using MapKey_t = typename Map::key_type;
    using Mapped_t = std::remove_reference_t<decltype(std::declval<Map &>().begin()->second)>; // const when the map is const

    static constexpr bool kScalarElements = std::is_same_v<Create, NoCreate_t>;

    using CreateResult_t = typename CreateResultOf<Create, const MapKey_t &, Mapped_t &>::type;

    static constexpr bool kCreatesViewModels = CreatesViewModel_v<CreateResult_t>;

    static_assert(IsKey_v<MapKey_t>, "OverlayUi::ViewModel_t::List: the key of a std::map must be an integer or a std::string");
    static_assert(
        !kScalarElements || IsScalarValue_v<std::remove_const_t<Mapped_t>>,
        "OverlayUi::ViewModel_t::List: without an adapter, the elements must be bool, integers, floating point numbers, std::string or ImageRef_t");

    struct MapSlot_t
    {
        const void *Address = nullptr;
        std::shared_ptr<ViewModel_t> ViewModel;
        bool FailureReported = false; // The adapter threw for this element and it was reported: not again until it works.
    };

  public:
    MapList_t(Map *container, Create create)
        : _Container(container)
        , _Create(std::move(create))
    {
    }

    size_t Count() const override
    {
        AssertInAnyUiQueue();

        const size_t count = _Container->size();
        if constexpr (kCreatesViewModels)
        {
            // More ViewModels than elements: some elements were erased. Drop the ViewModels of the keys that are gone.
            if (_Slots.size() > count)
            {
                for (auto it = _Slots.begin(); it != _Slots.end();)
                {
                    if (_Container->find(it->first) == _Container->end())
                        it = _Slots.erase(it);
                    else
                        ++it;
                }
            }
        }
        return count;
    }

    Value_t At(size_t index) const override
    {
        AssertInAnyUiQueue();

        if (index >= _Container->size())
            return Value_t();

        auto element = _Container->begin();
        std::advance(element, static_cast<std::ptrdiff_t>(index));

        if constexpr (kScalarElements)
        {
            return Value_t(element->second);
        }
        else
        {
            MapSlot_t *slotInUse = nullptr;
            try
            {
                if constexpr (kCreatesViewModels)
                {
                    auto slotIt = _Slots.find(element->first);
                    if (slotIt == _Slots.end())
                        slotIt = _Slots.emplace(element->first, MapSlot_t()).first;

                    MapSlot_t &slot     = slotIt->second;
                    slotInUse           = &slot;
                    const void *address = std::addressof(element->second);
                    if (slot.ViewModel == nullptr || slot.Address != address)
                    {
                        slot.ViewModel.reset();
                        slot.Address   = address;
                        slot.ViewModel = _Create(std::as_const(element->first), element->second);
                    }
                    slot.FailureReported = false;
                    return Value_t::FromViewModel(slot.ViewModel.get());
                }
                else
                {
                    static_assert(
                        std::is_constructible_v<Value_t, CreateResult_t>,
                        "OverlayUi::ViewModel_t::List: the adapter must return a std::unique_ptr or std::shared_ptr of a ViewModel, or a scalar");
                    Value_t value              = Value_t(_Create(std::as_const(element->first), element->second));
                    _ProjectionFailureReported = false;
                    return value;
                }
            }
            catch (...)
            {
                // A ViewModel is remembered with its element; a projection has nothing to attach the failure to: once for the list.
                bool &reported = slotInUse != nullptr ? slotInUse->FailureReported : _ProjectionFailureReported;
                if (!reported)
                {
                    reported = true;
                    Details::ReportCurrentUiException();
                }
                return Value_t();
            }
        }
    }

    Value_t KeyAt(size_t index) const override
    {
        AssertInAnyUiQueue();

        if (index >= _Container->size())
            return Value_t();

        auto element = _Container->begin();
        std::advance(element, static_cast<std::ptrdiff_t>(index));
        return KeyToValue(element->first);
    }

  private:
    Map *_Container;
    mutable Create _Create;
    mutable std::map<MapKey_t, MapSlot_t, typename Map::key_compare> _Slots;
    mutable bool _ProjectionFailureReported = false;
};

} // namespace Details

} // namespace OverlayUi
