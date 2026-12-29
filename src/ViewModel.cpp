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

#include <OverlayUi/ViewModel.h>

#include <OverlayUi/Log.h>

#include "Names.h"

#include <algorithm>
#include <exception>
#include <map>

#include <nlohmann/json.hpp>

namespace OverlayUi
{

namespace
{

using Json_t = nlohmann::ordered_json;

using Details::IsValidName;

Json_t DescribeMembers(const std::vector<MemberInfo_t> &members);

Json_t DescribeJson(const ViewModel_t &viewModel)
{
    return DescribeMembers(viewModel.Members());
}

Json_t DescribeMembers(const std::vector<MemberInfo_t> &members)
{
    Json_t properties = Json_t::array();
    Json_t commands   = Json_t::array();
    for (const MemberInfo_t &member : members)
    {
        if (member.Kind == MemberKind_e::Command)
        {
            Json_t command;
            command["Name"]          = member.Name;
            command["HasCanExecute"] = member.HasCanExecute;
            commands.push_back(std::move(command));
        }
        else
        {
            Json_t property;
            property["Name"]     = member.Name;
            property["Type"]     = member.Type == ValueType_e::Null ? "Any" : ToString(member.Type);
            property["ReadOnly"] = member.ReadOnly;
            if (!member.ElementMembers.empty())
                property["Members"] = DescribeMembers(member.ElementMembers);
            properties.push_back(std::move(property));
        }
    }

    Json_t description;
    description["Properties"] = std::move(properties);
    description["Commands"]   = std::move(commands);
    return description;
}

// Reports the exception being handled, thrown by the code of the host for a member: `<what> "<name>": <exception>`. Call it from a catch block only.
void ReportMemberException(const char *what, const std::string &name) noexcept
{
    try
    {
        std::string message = std::string(what) + " \"" + name + "\": ";
        try
        {
            throw;
        }
        catch (const std::exception &e)
        {
            message += e.what();
        }
        catch (...)
        {
            message += "unknown exception";
        }
        ReportUiError(message.c_str());
    }
    catch (...)
    {
        ReportUiError("unknown exception");
    }
}

// The names come from the host and may not be valid UTF-8: replace instead of throwing.
std::string Dump(const Json_t &json)
{
    return json.dump(-1, ' ', false, Json_t::error_handler_t::replace);
}

} // namespace

const char *ToString(Status_e status) noexcept
{
    switch (status)
    {
        case Status_e::Ok: return "Ok";
        case Status_e::Unknown: return "Unknown";
        case Status_e::ReadOnly: return "ReadOnly";
        case Status_e::TypeMismatch: return "TypeMismatch";
        case Status_e::NotExecutable: return "NotExecutable";
        case Status_e::Failed: return "Failed";
    }
    return "Failed";
}

// ----- Command_t -------------------------------------------------------------------------------------------------------------------

Command_t::Command_t(std::string name, Execute_t execute, CanExecute_t canExecute)
    : _Name(std::move(name))
    , _Execute(std::move(execute))
    , _CanExecute(std::move(canExecute))
{
}

bool Command_t::CanExecute(const Value_t &parameter) const
{
    AssertInAnyUiQueue();

    if (!_CanExecute)
        return true;

    try
    {
        const bool result  = _CanExecute(parameter);
        _CanExecuteFailing = false;
        return result;
    }
    catch (...)
    {
        // A button asks on every frame: reported the first time, then not again until the predicate answers without throwing.
        if (!_CanExecuteFailing)
        {
            _CanExecuteFailing = true;
            Details::ReportCurrentUiException();
        }
        return false;
    }
}

Status_e Command_t::Execute(const Value_t &parameter) const
{
    AssertInAnyUiQueue();

    try
    {
        if (_CanExecute && !_CanExecute(parameter))
            return Status_e::NotExecutable;

        if (!_Execute)
            return Status_e::NotExecutable;

        _Execute(parameter);
        return Status_e::Ok;
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
        return Status_e::Failed;
    }
}

// ----- ViewModel_t -----------------------------------------------------------------------------------------------------------------

struct ViewModel_t::Impl_t
{
    struct Member_t
    {
        std::string Name;
        MemberKind_e Kind = MemberKind_e::Property;
        ValueType_e Type  = ValueType_e::Null;
        Getter_t Getter;
        Setter_t Setter;
        std::unique_ptr<Command_t> CommandObject;
        // The getter threw and it was reported: not reported again until it succeeds (a bound getter is read on every frame).
        mutable bool GetterFailing = false;
        std::vector<MemberInfo_t> ElementMembers;
    };

    // Declaration order. The members are never removed and never move: a Value_t of type Command borrows the command of a member.
    std::vector<std::unique_ptr<Member_t>> Members;
    std::map<std::string, Member_t *, std::less<>> Index;

    const Member_t *Find(std::string_view name) const
    {
        const auto it = Index.find(name);
        return it == Index.end() ? nullptr : it->second;
    }

    Member_t *Add(std::string_view name, const char *what)
    {
        if (!IsValidName(name))
        {
            OVERLAYUI_ERROR(
                "ViewModel: %s \"%.*s\" is not a valid name (letters, digits and '_', not starting with a digit): not declared",
                what,
                static_cast<int>(name.size()),
                name.data());
            return nullptr;
        }

        if (Find(name) != nullptr)
        {
            OVERLAYUI_ERROR("ViewModel: %s \"%.*s\": the name is already used: not declared", what, static_cast<int>(name.size()), name.data());
            return nullptr;
        }

        auto member  = std::make_unique<Member_t>();
        member->Name = std::string(name);

        Member_t *raw = member.get();
        Members.push_back(std::move(member));
        Index.emplace(raw->Name, raw);
        return raw;
    }
};

ViewModel_t::ViewModel_t()
    : _Impl(std::make_unique<Impl_t>())
{
}

ViewModel_t::~ViewModel_t() = default;

bool ViewModel_t::AddProperty(std::string_view name, ValueType_e type, Getter_t getter, Setter_t setter)
{
    if (!getter)
    {
        OVERLAYUI_ERROR("ViewModel: property \"%.*s\" has no getter: not declared", static_cast<int>(name.size()), name.data());
        return false;
    }

    Impl_t::Member_t *member = _Impl->Add(name, "property");
    if (member == nullptr)
        return false;

    member->Kind   = MemberKind_e::Property;
    member->Type   = type;
    member->Getter = std::move(getter);
    member->Setter = std::move(setter);
    return true;
}

bool ViewModel_t::AddCommand(std::string_view name, Command_t::Execute_t execute, Command_t::CanExecute_t canExecute)
{
    if (!execute)
    {
        OVERLAYUI_ERROR("ViewModel: command \"%.*s\" has no function: not declared", static_cast<int>(name.size()), name.data());
        return false;
    }

    Impl_t::Member_t *member = _Impl->Add(name, "command");
    if (member == nullptr)
        return false;

    member->Kind          = MemberKind_e::Command;
    member->Type          = ValueType_e::Command;
    member->CommandObject = std::make_unique<Command_t>(member->Name, std::move(execute), std::move(canExecute));
    return true;
}

bool ViewModel_t::_RejectNullContainer(std::string_view name)
{
    OVERLAYUI_ERROR("ViewModel: list \"%.*s\" has a null container: not declared", static_cast<int>(name.size()), name.data());
    return false;
}

bool ViewModel_t::List(std::string_view name, const IList_t *list)
{
    if (list == nullptr)
    {
        OVERLAYUI_ERROR("ViewModel: list \"%.*s\" is null: not declared", static_cast<int>(name.size()), name.data());
        return false;
    }

    return AddProperty(name, ValueType_e::List, [list]() -> Value_t { return Value_t::FromList(list); }, Setter_t());
}

bool ViewModel_t::List(std::string_view name, std::shared_ptr<const IList_t> list)
{
    if (list == nullptr)
    {
        OVERLAYUI_ERROR("ViewModel: list \"%.*s\" is null: not declared", static_cast<int>(name.size()), name.data());
        return false;
    }

    // The getter owns the list: it lives as long as the property.
    return AddProperty(name, ValueType_e::List, [list = std::move(list)]() -> Value_t { return Value_t::FromList(list.get()); }, Setter_t());
}

bool ViewModel_t::Child(std::string_view name, ViewModel_t *viewModel)
{
    if (viewModel == nullptr || viewModel == this)
    {
        OVERLAYUI_ERROR("ViewModel: child \"%.*s\" is %s: not declared", static_cast<int>(name.size()), name.data(), viewModel == nullptr ? "null" : "the ViewModel itself");
        return false;
    }

    return AddProperty(name, ValueType_e::ViewModel, [viewModel]() -> Value_t { return Value_t::FromViewModel(viewModel); }, Setter_t());
}

bool ViewModel_t::Child(std::string_view name, std::shared_ptr<ViewModel_t> viewModel)
{
    if (viewModel == nullptr || viewModel.get() == this)
    {
        OVERLAYUI_ERROR("ViewModel: child \"%.*s\" is %s: not declared", static_cast<int>(name.size()), name.data(), viewModel == nullptr ? "null" : "the ViewModel itself");
        return false;
    }

    return AddProperty(name, ValueType_e::ViewModel, [viewModel = std::move(viewModel)]() -> Value_t { return Value_t::FromViewModel(viewModel.get()); }, Setter_t());
}

GetResult_t ViewModel_t::Get(std::string_view name) const
{
    AssertInAnyUiQueue();

    const Impl_t::Member_t *member = _Impl->Find(name);
    if (member == nullptr)
        return {Status_e::Unknown, Value_t()};

    if (member->Kind == MemberKind_e::Command)
        return {Status_e::Ok, Value_t::FromCommand(member->CommandObject.get())};

    try
    {
        GetResult_t result{Status_e::Ok, member->Getter()};
        if (member->GetterFailing)
            member->GetterFailing = false;
        return result;
    }
    catch (...)
    {
        if (!member->GetterFailing)
        {
            member->GetterFailing = true;
            ReportMemberException("getter", member->Name);
        }
        return {Status_e::Failed, Value_t()};
    }
}

Status_e ViewModel_t::Set(std::string_view name, const Value_t &value)
{
    AssertInAnyUiQueue();

    const Impl_t::Member_t *member = _Impl->Find(name);
    if (member == nullptr)
        return Status_e::Unknown;

    if (member->Kind == MemberKind_e::Command || !member->Setter)
        return Status_e::ReadOnly;

    try
    {
        return member->Setter(value);
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
        return Status_e::Failed;
    }
}

Status_e ViewModel_t::Invoke(std::string_view name, const Value_t &parameter)
{
    AssertInAnyUiQueue();

    const Impl_t::Member_t *member = _Impl->Find(name);
    if (member == nullptr || member->Kind != MemberKind_e::Command)
        return Status_e::Unknown;

    return member->CommandObject->Execute(parameter);
}

std::vector<MemberInfo_t> ViewModel_t::Members() const
{
    AssertInAnyUiQueue();

    std::vector<MemberInfo_t> members;
    members.reserve(_Impl->Members.size());

    for (const auto &member : _Impl->Members)
    {
        MemberInfo_t info;
        info.Name           = member->Name;
        info.Kind           = member->Kind;
        info.Type           = member->Type;
        info.ElementMembers = member->ElementMembers;
        if (member->Kind == MemberKind_e::Command)
        {
            info.ReadOnly      = true;
            info.HasCanExecute = member->CommandObject->HasCanExecute();
        }
        else
        {
            info.ReadOnly = !member->Setter;
        }
        members.push_back(std::move(info));
    }
    return members;
}

bool ViewModel_t::SetMemberSchema(std::string_view name, const ViewModel_t &prototype)
{
    AssertInAnyUiQueue();
    try
    {
        auto found = _Impl->Index.find(name);
        if (found == _Impl->Index.end() || (found->second->Type != ValueType_e::List && found->second->Type != ValueType_e::ViewModel))
            return false;
        found->second->ElementMembers = prototype.Members();
        return true;
    }
    catch (...)
    {
        return false;
    }
}

std::string ViewModel_t::Describe() const
{
    AssertInAnyUiQueue();

    try
    {
        return Dump(DescribeJson(*this));
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
        return "{}";
    }
}

// ----- ViewModelRegistry_t ---------------------------------------------------------------------------------------------------------

ViewModelRegistry_t::ViewModelRegistry_t()  = default;
ViewModelRegistry_t::~ViewModelRegistry_t() = default;

void ViewModelRegistry_t::_RemoveExpired()
{
    _Entries.erase(std::remove_if(_Entries.begin(), _Entries.end(), [](const Entry_t &entry) { return entry.ViewModel.expired(); }), _Entries.end());
}

bool ViewModelRegistry_t::Register(std::string_view name, const std::shared_ptr<ViewModel_t> &viewModel)
{
    AssertInAnyUiQueue();

    if (!IsValidName(name) || viewModel == nullptr)
    {
        OVERLAYUI_ERROR("ViewModelRegistry: cannot register \"%.*s\": invalid name or null ViewModel", static_cast<int>(name.size()), name.data());
        return false;
    }

    _RemoveExpired();

    const auto it = std::find_if(_Entries.begin(), _Entries.end(), [name](const Entry_t &entry) { return entry.Name == name; });
    if (it != _Entries.end())
    {
        OVERLAYUI_ERROR("ViewModelRegistry: cannot register \"%.*s\": a ViewModel is already registered under this name", static_cast<int>(name.size()), name.data());
        return false;
    }

    _Entries.push_back(Entry_t{std::string(name), viewModel});
    return true;
}

bool ViewModelRegistry_t::Unregister(std::string_view name)
{
    AssertInAnyUiQueue();

    const auto it = std::find_if(_Entries.begin(), _Entries.end(), [name](const Entry_t &entry) { return entry.Name == name; });
    if (it == _Entries.end())
        return false;

    _Entries.erase(it);
    return true;
}

std::shared_ptr<ViewModel_t> ViewModelRegistry_t::Find(std::string_view name) const
{
    AssertInAnyUiQueue();

    for (const Entry_t &entry : _Entries)
    {
        if (entry.Name == name)
            return entry.ViewModel.lock();
    }
    return nullptr;
}

std::vector<std::string> ViewModelRegistry_t::Names() const
{
    AssertInAnyUiQueue();

    std::vector<std::string> names;
    for (const Entry_t &entry : _Entries)
    {
        if (!entry.ViewModel.expired())
            names.push_back(entry.Name);
    }
    return names;
}

std::string ViewModelRegistry_t::Describe() const
{
    AssertInAnyUiQueue();

    try
    {
        Json_t viewModels = Json_t::array();
        for (const Entry_t &entry : _Entries)
        {
            const std::shared_ptr<ViewModel_t> viewModel = entry.ViewModel.lock();
            if (viewModel == nullptr)
                continue;

            Json_t description = DescribeJson(*viewModel);
            Json_t item;
            item["Name"]       = entry.Name;
            item["Properties"] = std::move(description["Properties"]);
            item["Commands"]   = std::move(description["Commands"]);
            viewModels.push_back(std::move(item));
        }

        Json_t root;
        root["ViewModels"] = std::move(viewModels);
        return Dump(root);
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
        return "{}";
    }
}

} // namespace OverlayUi
