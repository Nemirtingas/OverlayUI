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

#include <OverlayUi/Control.h>
#include <OverlayUi/ControlRegistry.h>
#include <OverlayUi/Converter.h>
#include <OverlayUi/Document.h>
#include <OverlayUi/Style.h>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Loading a view
// --------------
// Three steps, each usable on its own:
//
//  1. Syntax:      ParseJsonDocument(text, limits) -> DocValue_t (Document.h). Any thread. Checks the size, the depth and the number of values.
//  2. Compilation: ViewLoader_t::Compile(document) -> a tree of ControlDesc_t. UI queue (the registries are). Every node is checked against the property
//                  table of its type; every value is converted once (literals converted, bindings parsed and bound to their converters). All the errors are
//                  collected, each with its JSON pointer; one error refuses the whole view.
//  3. Instantiation: ControlDesc_t::Instantiate() -> a tree of Control_t. UI queue. Cannot fail on the document (it was validated); only the code of the
//                  host can (a constructor or OnInitialized that throws), and then everything already created is destroyed and the error is returned.
//
// ViewLoader_t::Load does the three and gives a View_t, or the errors. Loading is all or nothing.
//
// A ControlDesc_t is immutable and shared: a view keeps its tree, and a template (ItemTemplate) is a ControlDesc_t that its control instantiates once
// per element. Instantiating copies the prepared values (a Bound_t shares its Binding_t), so it is cheap and never parses anything.
//
// Name scopes: the Names of the controls of a view must be unique in the view, except inside a template, which is a name scope of its own (each
// instance has the names of its template).

namespace OverlayUi
{

class CustomRendererRegistry_t;
class SvgLibrary_t;
class View_t;

namespace Details
{
class ViewCompiler_t;
}

// A validated control: its type, its prepared properties (all of them: the given ones and the defaults), its children and its location.
class ControlDesc_t : public std::enable_shared_from_this<ControlDesc_t>
{
  public:
    struct Property_t
    {
        const PropertyInfo_t *Info = nullptr;
        std::shared_ptr<const Details::PreparedValue_t> Value;
        bool Given = false; // In the document (false: the default).
    };

    struct Child_t
    {
        size_t Slot = 0;
        std::shared_ptr<const ControlDesc_t> Description;
    };

    const ControlType_t &Type() const { return *_Type; }
    const std::shared_ptr<const ControlType_t> &TypePtr() const { return _Type; }
    const std::string &Name() const { return _Name; }
    const std::string &StyleClass() const { return _Class; }
    // The JSON pointer of the control in its document.
    const std::string &Origin() const { return _Origin; }

    const std::vector<Property_t> &Properties() const { return _Properties; }
    const std::vector<Child_t> &Children() const { return _Children; }
    // The members of the node that the table of its type does not declare (null when the type does not accept free properties).
    const FreeProperties_t *FreeProperties() const { return _FreeProperties.get(); }

    // The style of the control from the layers that the document gives: the rules of the `Styles` of the view that match it, then its own `Style`
    // (Style.h, "cascade"). Resolved when the view was compiled. Null when there is none.
    const std::shared_ptr<const Style_t> &LocalStyle() const { return _LocalStyle; }

    // The style the control is drawn with: the global sheet of the host (null: none) under LocalStyle(). Resolved the first time it is asked for a given
    // sheet and kept (every instance of a template shares it): a frame resolves nothing, a new sheet is resolved at the next frame. UI queue only. Null
    // when there is no style. The pointer is valid until the next call with another sheet: use it at once.
    const Style_t *EffectiveStyle(const StyleSheet_t *global) const;

    // True when the document gave the property.
    bool IsGiven(std::string_view property) const;

    // Creates the control and its children (not the templates: the controls that own them instantiate them). UI queue. Returns null when the code of
    // the host threw: everything created is destroyed, and `error` (when not null) receives the message; otherwise the message is reported with
    // ReportUiError.
    std::unique_ptr<Control_t> Instantiate(std::string *error = nullptr) const;

  private:
    friend class Details::ViewCompiler_t;

    std::unique_ptr<Control_t> _Instantiate() const;

    std::shared_ptr<const ControlType_t> _Type;
    std::string _Name;
    std::string _Class;
    std::string _Origin;
    std::vector<Property_t> _Properties;
    std::vector<Child_t> _Children;
    std::shared_ptr<const FreeProperties_t> _FreeProperties;
    std::shared_ptr<const Style_t> _LocalStyle;
    bool _HasInlineStyle = false;

    // The cache of EffectiveStyle: the resolution for the global sheet `_EffectiveSheetId` (0: none yet).
    mutable uint64_t _EffectiveSheetId = 0;
    mutable std::shared_ptr<const Style_t> _Effective;
};

struct LoadOptions_t
{
    LoadLimits_t Limits;

    // Members of the root object that belong to the view rather than to its root control ("Styles", "ShowWhen" for UiHost_t).
    // They are not checked against the table of the root control: they are given back as they are in CompiledView_t::ViewProperties.
    // The one named kViewStylesProperty ("Styles") is also read as the style sheet of the view (Style.h): it is compiled before the controls, so that
    // each control resolves its rules, and its errors (pointer "/Styles/...") come first in the list of errors.
    std::vector<std::string> ViewProperties;

    // The fonts that a `Font` declaration of a style may name (Style.h). Not owned: it must outlive the loader. Null: every `Font` is refused.
    const FontRegistry_t *Fonts = nullptr;

    // The compilation stops after this many errors.
    size_t MaxErrors = 50;

    // The draw functions that the `Custom` control may name with its `Renderer` property (CustomRenderer.h). Not owned: it must outlive the loader (a
    // view keeps the draw functions it uses alive by itself). Null: no renderer is registered, so every `Custom` is refused.
    const CustomRendererRegistry_t *CustomRenderers = nullptr;

    // The SVG sources that the `Svg` control may name with its `Source` property (Svg.h). Not owned: it must outlive the loader. Null: every `Svg` is
    // refused.
    const SvgLibrary_t *Svgs = nullptr;
};

struct CompiledView_t
{
    bool Ok = false;
    std::shared_ptr<const ControlDesc_t> Root; // Null when not Ok.
    std::vector<DocMember_t> ViewProperties;   // The members named by LoadOptions_t::ViewProperties, in document order.
    std::vector<LoadError_t> Errors;           // In document order.
};

struct ViewLoadResult_t
{
    std::unique_ptr<View_t> View; // Null when the view was refused.
    std::vector<LoadError_t> Errors;

    bool Ok() const { return View != nullptr; }

    // The errors, one per line ("<pointer>: <message>").
    std::string ErrorText() const;
};

// Loads views against the registered controls and converters. Holds references: the registries must outlive it. UI queue (except ParseJsonDocument).
class ViewLoader_t
{
  public:
    // `converters` may be null: then a binding that names a converter is an error.
    ViewLoader_t(const ControlRegistry_t &controls, const ConverterRegistry_t *converters, LoadOptions_t options = {});

    const LoadOptions_t &Options() const { return _Options; }

    // Step 2: checks a document (its root is a control) and prepares it.
    CompiledView_t Compile(const DocValue_t &document) const;

    // Steps 1 to 3: a View_t named `id`, or the errors.
    ViewLoadResult_t Load(std::string id, std::string_view json) const;
    ViewLoadResult_t Load(std::string id, const DocValue_t &document) const;

    // Step 3 for a compiled view (compile once, instantiate several views).
    ViewLoadResult_t Instantiate(std::string id, const CompiledView_t &compiled) const;

  private:
    const ControlRegistry_t &_Controls;
    const ConverterRegistry_t *_Converters;
    LoadOptions_t _Options;
};

} // namespace OverlayUi
