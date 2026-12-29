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

#include <OverlayUi/ViewLoader.h>

#include <OverlayUi/UiQueue.h>
#include <OverlayUi/View.h>

#include "Names.h"

#include <algorithm>
#include <exception>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>

namespace OverlayUi
{

// ----- ControlDesc_t ---------------------------------------------------------------------------------------------------------------------

bool ControlDesc_t::IsGiven(std::string_view property) const
{
    for (const Property_t &entry : _Properties)
    {
        if (entry.Info->Name() == property)
            return entry.Given;
    }
    if (_FreeProperties != nullptr && _FreeProperties->Find(property) != nullptr)
        return true;
    return property == "Name" ? !_Name.empty() : property == "Class" ? !_Class.empty() : property == "Style" ? _HasInlineStyle : false;
}

const Style_t *ControlDesc_t::EffectiveStyle(const StyleSheet_t *global) const
{
    if (global == nullptr || global->Rules().empty())
        return _LocalStyle.get();

    if (_EffectiveSheetId != global->Id())
    {
        // The global layer is the lowest: the view's rules and the inline style are merged over it.
        Style_t resolved = global->Resolve(StyleTarget_t{_Type->Name(), _Class, _Name});
        if (_LocalStyle != nullptr)
            resolved.Merge(*_LocalStyle);

        _Effective        = resolved.IsEmpty() ? nullptr : std::make_shared<const Style_t>(std::move(resolved));
        _EffectiveSheetId = global->Id();
    }
    return _Effective.get();
}

std::unique_ptr<Control_t> ControlDesc_t::_Instantiate() const
{
    std::unique_ptr<Control_t> control = _Type->Create();
    if (control == nullptr)
        throw std::runtime_error("the factory of \"" + _Type->Name() + "\" returned no control");

    control->_Desc = shared_from_this();
    for (const Property_t &property : _Properties)
        property.Info->Accessor()->Apply(*control, *property.Value);

    if (const Details::FreePropertiesAccessor_t *freeAccessor = _Type->FreeAccessor())
        freeAccessor->Apply(*control, *_FreeProperties);

    for (const Child_t &child : _Children)
        control->_AddChild(child.Description->_Instantiate(), child.Slot);

    control->OnInitialized();
    return control;
}

std::unique_ptr<Control_t> ControlDesc_t::Instantiate(std::string *error) const
{
    AssertInAnyUiQueue();

    try
    {
        return _Instantiate();
    }
    catch (...)
    {
        // Whatever was created is already destroyed by the unwinding (the children are owned as they are added).
        std::string message;
        try
        {
            throw;
        }
        catch (const std::exception &e)
        {
            message = e.what();
        }
        catch (...)
        {
            message = "unknown exception";
        }

        message = "creating the controls failed: " + message;
        if (error != nullptr)
            *error = std::move(message);
        else
            ReportUiError(message.c_str());
        return nullptr;
    }
}

// ----- The compiler ---------------------------------------------------------------------------------------------------------------------

namespace Details
{

class ViewCompiler_t
{
  public:
    ViewCompiler_t(const ControlRegistry_t &controls, const ConverterRegistry_t *converters, const LoadOptions_t &options, std::vector<LoadError_t> &errors)
        : _Controls(controls)
        , _Converters(converters)
        , _Options(options)
        , _Errors(errors)
    {
    }

    std::shared_ptr<const ControlDesc_t> CompileRoot(const DocValue_t &document, std::vector<DocMember_t> &viewProperties)
    {
        // The sheet of the view first: every control resolves its rules when it is compiled.
        if (document.IsObject() && _IsViewProperty(kViewStylesProperty))
        {
            if (const DocValue_t *styles = document.Find(kViewStylesProperty))
            {
                StyleSheetResult_t sheet = StyleSheet_t::FromDocument(*styles, _Options.Fonts, AppendPointer("", kViewStylesProperty), _Options.MaxErrors);
                if (sheet.Ok())
                    _ViewStyles = std::move(sheet.Sheet);
                else
                    std::move(sheet.Errors.begin(), sheet.Errors.end(), std::back_inserter(_Errors));
            }
        }

        NameScope_t scope;
        return _Compile(document, std::string(), 1, scope, &viewProperties);
    }

  private:
    using NameScope_t = std::set<std::string, std::less<>>;

    bool _Full() const { return _Errors.size() >= _Options.MaxErrors; }

    void _Fail(LoadErrorKind_e kind, const std::string &pointer, std::string message)
    {
        LoadError_t error;
        error.Kind    = kind;
        error.Pointer = pointer;
        error.Message = std::move(message);
        _Errors.push_back(std::move(error));
    }

    bool _IsViewProperty(std::string_view key) const { return std::find(_Options.ViewProperties.begin(), _Options.ViewProperties.end(), key) != _Options.ViewProperties.end(); }

    // A literal string of the base properties Name and Class.
    std::optional<std::string> _BaseString(const DocValue_t &value, const LoadContext_t &context)
    {
        if (!value.IsString())
        {
            context.Fail(LoadErrorKind_e::InvalidValue, ExpectedMessage("String", value));
            return std::nullopt;
        }
        return LiteralText(value.GetString(), context);
    }

    std::shared_ptr<const ControlDesc_t> _Compile(const DocValue_t &node, const std::string &pointer, size_t depth, NameScope_t &scope, std::vector<DocMember_t> *viewProperties)
    {
        if (depth > _Options.Limits.MaxDepth)
        {
            _Fail(LoadErrorKind_e::Limit, pointer, "controls are nested deeper than " + std::to_string(_Options.Limits.MaxDepth) + " levels");
            return nullptr;
        }

        if (!node.IsObject())
        {
            _Fail(LoadErrorKind_e::InvalidValue, pointer, ExpectedMessage("control (an object with a \"Type\")", node));
            return nullptr;
        }

        const DocValue_t *typeName = node.Find("Type");
        if (typeName == nullptr)
        {
            _Fail(LoadErrorKind_e::MissingProperty, pointer, "a control needs a \"Type\"");
            return nullptr;
        }
        if (!typeName->IsString())
        {
            _Fail(LoadErrorKind_e::InvalidValue, AppendPointer(pointer, "Type"), ExpectedMessage("String", *typeName));
            return nullptr;
        }

        std::shared_ptr<const ControlType_t> type = _Controls.Find(typeName->GetString());
        if (type == nullptr)
        {
            _Fail(LoadErrorKind_e::UnknownType, AppendPointer(pointer, "Type"), "unknown control type \"" + typeName->GetString() + "\"");
            return nullptr;
        }

        auto description     = std::make_shared<ControlDesc_t>();
        description->_Type   = type;
        description->_Origin = pointer;

        bool ok = true;
        std::shared_ptr<FreeProperties_t> freeProperties;
        if (type->AcceptsFreeProperties())
            freeProperties = std::make_shared<FreeProperties_t>();
        std::vector<const PropertyInfo_t *> given;
        std::vector<std::pair<const PropertyInfo_t *, std::shared_ptr<const PreparedValue_t>>> prepared;
        std::optional<Style_t> inlineStyle;

        for (const DocMember_t &member : node.Members())
        {
            if (_Full())
                return nullptr;

            if (member.Key == "Type")
                continue;

            const std::string memberPointer = AppendPointer(pointer, member.Key);
            const LoadContext_t context(_Converters, &_Errors, memberPointer, _Options.CustomRenderers, _Options.Svgs);

            if (viewProperties != nullptr && _IsViewProperty(member.Key))
            {
                viewProperties->push_back(member);
                continue;
            }

            const PropertyInfo_t *property = type->Find(member.Key);
            if (property == nullptr && type->AcceptsFreeProperties())
            {
                // A free property: a literal or a binding, read by the control.
                std::optional<Bound_t<Value_t>> bound = PrepareBound<Value_t>(member.Value, context);
                if (bound)
                    freeProperties->Add(member.Key, std::move(*bound));
                else
                    ok = false;
                continue;
            }

            if (property == nullptr)
            {
                _Fail(LoadErrorKind_e::UnknownProperty, memberPointer, "\"" + type->Name() + "\" has no property \"" + member.Key + "\"");
                ok = false;
                continue;
            }
            given.push_back(property);

            switch (property->Kind())
            {
                case PropertyKind_e::Value:
                {
                    if (property->Accessor() == nullptr && property->Name() == "Style")
                    {
                        // The inline style: a block of declarations, resolved over the view's rules below.
                        std::optional<Style_t> style = ParseStyleBlock(member.Value, _Options.Fonts, memberPointer, _Errors, _Options.MaxErrors);
                        if (style)
                            inlineStyle = std::move(style);
                        else
                            ok = false;
                        break;
                    }

                    if (property->Accessor() == nullptr)
                    {
                        // Name and Class: kept by the description.
                        std::optional<std::string> text = _BaseString(member.Value, context);
                        if (!text)
                        {
                            ok = false;
                            break;
                        }

                        if (property->Name() == "Name")
                        {
                            if (!Details::IsValidName(*text))
                            {
                                context.Fail(LoadErrorKind_e::InvalidValue, "\"" + *text + "\" is not a valid name (letters, digits and '_', not starting with a digit)");
                                ok = false;
                            }
                            else if (!scope.insert(*text).second)
                            {
                                context.Fail(LoadErrorKind_e::DuplicateName, "the Name \"" + *text + "\" is already used in this view");
                                ok = false;
                            }
                            description->_Name = std::move(*text);
                        }
                        else
                        {
                            description->_Class = std::move(*text);
                        }
                        break;
                    }

                    std::shared_ptr<const PreparedValue_t> value = property->Accessor()->Prepare(member.Value, context);
                    if (value == nullptr)
                        ok = false;
                    else
                        prepared.emplace_back(property, std::move(value));
                    break;
                }

                case PropertyKind_e::Content:
                {
                    std::shared_ptr<const ControlDesc_t> child = _Compile(member.Value, memberPointer, depth + 1, scope, nullptr);
                    if (child == nullptr)
                        ok = false;
                    else
                        description->_Children.push_back(ControlDesc_t::Child_t{property->Slot(), std::move(child)});
                    break;
                }

                case PropertyKind_e::Children:
                {
                    if (!member.Value.IsArray())
                    {
                        context.Fail(LoadErrorKind_e::InvalidValue, ExpectedMessage("array of controls", member.Value));
                        ok = false;
                        break;
                    }

                    for (size_t i = 0; i < member.Value.Items().size(); ++i)
                    {
                        std::shared_ptr<const ControlDesc_t> child = _Compile(member.Value.Items()[i], AppendPointer(memberPointer, i), depth + 1, scope, nullptr);
                        if (child == nullptr)
                            ok = false;
                        else
                            description->_Children.push_back(ControlDesc_t::Child_t{property->Slot(), std::move(child)});
                    }
                    break;
                }

                case PropertyKind_e::Template:
                {
                    // A name scope of its own: each instance has the names of the template.
                    NameScope_t templateScope;
                    std::shared_ptr<const ControlDesc_t> templateDescription = _Compile(member.Value, memberPointer, depth + 1, templateScope, nullptr);
                    if (templateDescription == nullptr)
                        ok = false;
                    else
                        prepared.emplace_back(property, WrapTemplate(std::move(templateDescription)));
                    break;
                }
            }
        }

        // Required properties, and the defaults of the absent ones.
        for (const auto &property : type->Properties())
        {
            const bool isGiven = std::find(given.begin(), given.end(), property.get()) != given.end();
            if (!isGiven && property->IsRequired())
            {
                _Fail(LoadErrorKind_e::MissingProperty, pointer, "\"" + type->Name() + "\" requires the property \"" + property->Name() + "\"");
                ok = false;
                continue;
            }

            if (property->Accessor() == nullptr || (property->Kind() != PropertyKind_e::Value && property->Kind() != PropertyKind_e::Template))
                continue;

            ControlDesc_t::Property_t entry;
            entry.Info       = property.get();
            const auto found = std::find_if(prepared.begin(), prepared.end(), [&](const auto &item) { return item.first == property.get(); });
            if (found != prepared.end())
            {
                entry.Value = found->second;
                entry.Given = true;
            }
            else
            {
                entry.Value = property->Kind() == PropertyKind_e::Template ? WrapTemplate(nullptr) : property->PreparedDefault();
            }
            description->_Properties.push_back(std::move(entry));
        }

        // The style of the control from the layers of the document: the rules of the view's sheet that match it, then its inline style. The global
        // layer is under them and is resolved when the control is first drawn with a given sheet (ControlDesc_t::EffectiveStyle).
        Style_t local;
        if (_ViewStyles != nullptr && !_ViewStyles->Rules().empty())
            local = _ViewStyles->Resolve(StyleTarget_t{type->Name(), description->_Class, description->_Name});
        if (inlineStyle)
            local.Merge(*inlineStyle);
        if (!local.IsEmpty())
            description->_LocalStyle = std::make_shared<const Style_t>(std::move(local));
        description->_HasInlineStyle = inlineStyle.has_value();

        description->_FreeProperties = std::move(freeProperties);
        return ok ? description : nullptr;
    }

    const ControlRegistry_t &_Controls;
    const ConverterRegistry_t *_Converters;
    const LoadOptions_t &_Options;
    std::vector<LoadError_t> &_Errors;
    std::shared_ptr<const StyleSheet_t> _ViewStyles; // The `Styles` of the view; null when there is none or it has errors.
};

} // namespace Details

// ----- ViewLoader_t ---------------------------------------------------------------------------------------------------------------------

std::string ViewLoadResult_t::ErrorText() const
{
    std::string text;
    for (const LoadError_t &error : Errors)
    {
        if (!text.empty())
            text += '\n';
        text += error.ToString();
    }
    return text;
}

ViewLoader_t::ViewLoader_t(const ControlRegistry_t &controls, const ConverterRegistry_t *converters, LoadOptions_t options)
    : _Controls(controls)
    , _Converters(converters)
    , _Options(std::move(options))
{
    if (_Options.MaxErrors == 0)
        _Options.MaxErrors = 1;
}

CompiledView_t ViewLoader_t::Compile(const DocValue_t &document) const
{
    AssertInAnyUiQueue();

    CompiledView_t compiled;
    try
    {
        Details::ViewCompiler_t compiler(_Controls, _Converters, _Options, compiled.Errors);
        std::shared_ptr<const ControlDesc_t> root = compiler.CompileRoot(document, compiled.ViewProperties);

        if (compiled.Errors.size() >= _Options.MaxErrors)
        {
            LoadError_t error;
            error.Kind    = compiled.Errors.back().Kind;
            error.Message = "too many errors: the check stopped after " + std::to_string(_Options.MaxErrors);
            compiled.Errors.push_back(std::move(error));
        }

        if (root != nullptr && compiled.Errors.empty())
        {
            compiled.Ok   = true;
            compiled.Root = std::move(root);
        }
        else
        {
            compiled.ViewProperties.clear();
            if (compiled.Errors.empty())
            {
                LoadError_t error;
                error.Kind    = LoadErrorKind_e::InvalidValue;
                error.Message = "the view was refused";
                compiled.Errors.push_back(std::move(error));
            }
        }
    }
    catch (...)
    {
        // Out of memory, or an exception of a converter lookup: refuse the view.
        compiled.Ok = false;
        compiled.Root.reset();
        compiled.ViewProperties.clear();
        LoadError_t error;
        error.Kind = LoadErrorKind_e::Failed;
        try
        {
            throw;
        }
        catch (const std::exception &e)
        {
            error.Message = e.what();
        }
        catch (...)
        {
            error.Message = "unknown exception";
        }
        compiled.Errors.push_back(std::move(error));
    }
    return compiled;
}

ViewLoadResult_t ViewLoader_t::Instantiate(std::string id, const CompiledView_t &compiled) const
{
    AssertInAnyUiQueue();

    ViewLoadResult_t result;
    if (!compiled.Ok || compiled.Root == nullptr)
    {
        result.Errors = compiled.Errors;
        return result;
    }

    std::string error;
    std::unique_ptr<Control_t> root = compiled.Root->Instantiate(&error);
    if (root == nullptr)
    {
        LoadError_t loadError;
        loadError.Kind    = LoadErrorKind_e::Failed;
        loadError.Message = std::move(error);
        result.Errors.push_back(std::move(loadError));
        return result;
    }

    result.View.reset(new View_t(std::move(id), compiled.Root, std::move(root), compiled.ViewProperties));
    return result;
}

ViewLoadResult_t ViewLoader_t::Load(std::string id, const DocValue_t &document) const
{
    return Instantiate(std::move(id), Compile(document));
}

ViewLoadResult_t ViewLoader_t::Load(std::string id, std::string_view json) const
{
    DocumentResult_t parsed = ParseJsonDocument(json, _Options.Limits);
    if (!parsed.Ok)
    {
        ViewLoadResult_t result;
        result.Errors.push_back(std::move(parsed.Error));
        return result;
    }
    return Load(std::move(id), parsed.Document);
}

} // namespace OverlayUi
