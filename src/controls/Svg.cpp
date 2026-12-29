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
#include "DiagnosticsInternal.h"
#include "SvgImage.h"
#include "SvgInternal.h"

#include <OverlayUi/ImageStore.h>
#include <OverlayUi/Svg.h>
#include <OverlayUi/UiQueue.h>

#include <cmath>
#include <limits>

namespace OverlayUi::Details
{

namespace
{

// An element of the document of the parent `Svg`, by id (Svg.h, "Element overrides"). Only meaningful in the `Elements` of an `Svg`: it draws nothing.
//  - Id:       literal, required. The id of the element in the document.
//  - Fill, Stroke: bindable colors (TryParseColor); empty: the paint of the document.
//  - TranslateX, TranslateY (user units), ScaleX, ScaleY, Rotate (degrees): bindable numbers; the defaults (0, 0, 1, 1, 0) change nothing.
//  - Visible (base property): false hides the element and its descendants; true keeps the visibility of the document.
class SvgElement_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<SvgElement_t> &type)
    {
        type.Property("Id", &SvgElement_t::_Id).Required().Describe("The id of the element in the SVG document");
        type.Property("Fill", &SvgElement_t::_Fill).Describe("A color that replaces the fill of the element; empty: the document's");
        type.Property("Stroke", &SvgElement_t::_Stroke).Describe("A color that replaces the stroke of the element; empty: the document's");
        type.Property("TranslateX", &SvgElement_t::_TranslateX).Describe("User units, in the coordinates of the parent element");
        type.Property("TranslateY", &SvgElement_t::_TranslateY).Describe("User units, in the coordinates of the parent element");
        type.Property("ScaleX", &SvgElement_t::_ScaleX).Default(1.0).Describe("Scale around the origin of the parent coordinates");
        type.Property("ScaleY", &SvgElement_t::_ScaleY).Default(1.0).Describe("Scale around the origin of the parent coordinates");
        type.Property("Rotate", &SvgElement_t::_Rotate).Describe("Degrees, around the origin of the parent coordinates");
    }

    // The override of this element in `context` (its own binding context).
    SvgElementOverride_t Read(const BindingContext_t &context, bool visible) const
    {
        SvgElementOverride_t element;
        element.Fill   = _Fill.Get(context);
        element.Stroke = _Stroke.Get(context);
        element.Hidden = !visible;

        const Bound_t<double> *components[] = {&_TranslateX, &_TranslateY, &_ScaleX, &_ScaleY, &_Rotate};
        bool any                            = false;
        for (const Bound_t<double> *component : components)
            any = any || component->IsBound();
        SvgTransform_t transform;
        transform.TranslateX = _TranslateX.Get(context);
        transform.TranslateY = _TranslateY.Get(context);
        transform.ScaleX     = _ScaleX.Get(context);
        transform.ScaleY     = _ScaleY.Get(context);
        transform.Rotate     = _Rotate.Get(context);
        for (const Bound_t<double> *component : components)
        {
            // A value that does not convert (reported by the binding) invalidates the whole transform, like a value that is not finite.
            if (component->LastStatus() == BoundStatus_e::Failed)
                transform.Rotate = std::numeric_limits<double>::quiet_NaN();
        }
        if (any || transform != SvgTransform_t())
            element.Transform = transform;
        return element;
    }

    const std::string &Id() const { return _Id; }

  protected:
    void OnDraw(const DrawContext_t &) override {}

  private:
    std::string _Id;
    Bound_t<std::string> _Fill;
    Bound_t<std::string> _Stroke;
    Bound_t<double> _TranslateX;
    Bound_t<double> _TranslateY;
    Bound_t<double> _ScaleX;
    Bound_t<double> _ScaleY;
    Bound_t<double> _Rotate;
};

// A registered SVG document (Svg.h), rasterized at the size of the control in physical pixels.
//  - Source:   literal, required: the name of a source of UiHost_t::Svgs().
//  - Width, Height: bindable pixels. Both 0 (default): the intrinsic size of the document. One of them: the other follows its aspect ratio. Both:
//              the document is fitted inside, centered, with its aspect ratio. Negative: the space left in the container (-1 fills the width, or the
//              height left below the control; -N leaves N-1 pixels), like ImGui::SetNextItemWidth: the SVG follows the size of its window.
//  - Elements: SvgElement children, the per-element overrides of this instance.
//  - Enabled, Tooltip: see SimpleControl.h.
// A missing source, a refused size or an exhausted budget draws an empty space of the size (never the previous image) and is reported once, until it
// changes or recovers. A new raster replaces the image on screen once the renderer has loaded its texture: the previous one is drawn meanwhile.
class Svg_t final : public SimpleControl_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Svg_t> &type)
    {
        type.Reference<SvgSourceRef_t>("Source", &Svg_t::_Source, ResolveSvgSource).Required().Describe("The name of an SVG source registered by the host (UiHost_t::Svgs)");
        type.Property("Height", &Svg_t::_Height).Describe("Pixels. 0: from Width and the aspect ratio, or the intrinsic size; -1: the height left in the container");
        type.Children("Elements").Describe("SvgElement children: per-element overrides (fill, stroke, visibility, transform)");
        DeclareCommon(type);
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const BindingContext_t &binding = context.Binding();
        if (_Source == nullptr)
            return;

        // The overrides of the children, each read in its own binding context.
        std::map<std::string, SvgElementOverride_t> overrides;
        std::string problems;
        for (const auto &child : Children())
        {
            const auto *element = dynamic_cast<const SvgElement_t *>(child.get());
            if (element == nullptr)
            {
                problems += "Svg '" + _Source->Name() + "': Elements may only hold SvgElement controls (found " + child->TypeName() + ")\n";
                continue;
            }
            if (overrides.count(element->Id()) != 0)
            {
                problems += "Svg '" + _Source->Name() + "': two SvgElement with the id '" + element->Id() + "'; the first one is used\n";
                continue;
            }
            overrides.emplace(element->Id(), element->Read(element->ContextFor(binding), element->IsVisible(binding)));
        }

        // Layout.
        float intrinsicWidth  = 0.0f;
        float intrinsicHeight = 0.0f;
        SvgIntrinsicSize(*_Source, intrinsicWidth, intrinsicHeight);
        const float aspect = intrinsicWidth > 0.0f && intrinsicHeight > 0.0f ? intrinsicWidth / intrinsicHeight : 1.0f;
        float width        = WidthOf(context);
        float height       = _Height.Get(binding);
        if (!std::isfinite(width))
            width = 0.0f;
        if (!std::isfinite(height))
            height = 0.0f;
        // Negative: the space left in the container, -1 fills it, -N leaves N-1 pixels (ImGui::SetNextItemWidth).
        const ImVec2 available = ImGui::GetContentRegionAvail();
        if (width < 0.0f)
            width = std::max(1.0f, std::floor(available.x + width + 1.0f));
        if (height < 0.0f)
            height = std::max(1.0f, std::floor(available.y + height + 1.0f));
        if (width <= 0.0f && height <= 0.0f)
        {
            width  = intrinsicWidth;
            height = intrinsicHeight;
        }
        else if (width <= 0.0f)
            width = height * aspect;
        else if (height <= 0.0f)
            height = width / aspect;

        const ImageRef_t image = _Image.Update(*_Source, std::move(overrides), width, height, problems);
        _Problems.Report(Origin(), problems);

        BeginItem(context);
        if (image.IsValid())
            ImGui::Image(ImTextureRef(image.Texture), ImVec2(width, height));
        else
            ImGui::Dummy(ImVec2(width, height));
        EndItem(context);
    }

  private:
    std::shared_ptr<const SvgSourceRef_t> _Source;
    Bound_t<float> _Height;

    SvgImage_t _Image;
    ProblemReport_t _Problems;
};

} // namespace

std::shared_ptr<const SvgSourceRef_t> ResolveSvgSource(const std::string &name, const LoadContext_t &context)
{
    if (context.Svgs() == nullptr)
    {
        context.Fail(LoadErrorKind_e::InvalidValue, "the host has no SVG library");
        return nullptr;
    }
    if (name.empty())
    {
        context.Fail(LoadErrorKind_e::InvalidValue, "an SVG source name is required");
        return nullptr;
    }
    return std::make_shared<SvgSourceRef_t>(name, context.Svgs()->Core());
}

void SvgIntrinsicSize(const SvgSourceRef_t &source, float &width, float &height)
{
    const std::shared_ptr<const SvgSource_t> found = source.Library()->Find(source.Name());
    width                                          = found ? found->Width : 0.0f;
    height                                         = found ? found->Height : 0.0f;
}

ImageRef_t SvgImage_t::Update(const SvgSourceRef_t &source, std::map<std::string, SvgElementOverride_t> overrides, float width, float height, std::string &problems)
{
    if (_Instance == nullptr)
        _Instance = std::make_unique<SvgInstance_t>(source.Library(), source.Name());
    _Instance->SetOverrides(std::move(overrides));

    // Rasterization at the framebuffer scale.
    ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    if (!(scale.x > 0.0f) || !std::isfinite(scale.x))
        scale.x = 1.0f;
    if (!(scale.y > 0.0f) || !std::isfinite(scale.y))
        scale.y = 1.0f;
    auto physical = [](float logical, float factor) -> uint32_t
    {
        const double value = std::round(static_cast<double>(logical) * factor);
        return value <= 0.0 ? 0u : (value >= 4294967295.0 ? 4294967295u : static_cast<uint32_t>(value));
    };
    const SvgRasterResult_t result = _Instance->Rasterize(physical(width, scale.x), physical(height, scale.y));

    for (const std::string &warning : result.Warnings)
        problems += warning + "\n";
    if (!result.Result.Ok())
        problems += result.Result.Message + "\n";

    ImageStore_t *store = source.Library()->Images;
    if (store == nullptr && !result.Raster.IsEmpty())
        problems += "Svg '" + source.Name() + "': the host has no ImageStore_t (UiHostOptions_t::Images)\n";

    // The image of the current raster, made again only when the raster changes.
    if (result.Raster.IsEmpty() || store == nullptr)
    {
        _Image.Reset();
        _ImageSerial = 0;
        _ImageStore  = nullptr;
    }
    else if (result.Raster.Serial != _ImageSerial || store != _ImageStore)
    {
        // An image of another store is never kept on screen.
        if (store != _ImageStore)
            _Image.Reset();
        // The slot keeps the previous raster on screen until the renderer has loaded this one (ImageSlot_t): no empty frame on a change.
        _Image       = store->Add(result.Raster.Pixels->data(), result.Raster.Width, result.Raster.Height, result.Raster.Pixels);
        _ImageSerial = result.Raster.Serial;
        _ImageStore  = store;
    }
    return _Image.Ref();
}

void ProblemReport_t::Report(const std::string &origin, const std::string &problems)
{
    if (problems == _Reported)
        return;
    _Reported = problems;
    if (problems.empty())
        return;
    const std::string message = problems.substr(0, problems.size() - 1);
    ReportUiError(message.c_str());
    // Also in the journal of the host (ui_diagnostics), at the pointer of the control, like a binding error.
    ReportBindingDiagnostic(origin, message);
}

void RegisterSvg(ControlRegistry_t &registry)
{
    registry.Register<Svg_t>("Svg");
    registry.Register<SvgElement_t>("SvgElement");
}

} // namespace OverlayUi::Details
