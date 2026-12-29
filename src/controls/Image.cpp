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

namespace OverlayUi::Details
{

namespace
{

// A texture of the renderer (an ImageRef_t of the ViewModel: a property of type ImageRef_t, given by the host).
//  - Source:  bindable image. A null or invalid image draws an empty space of the size below, so that the layout does not jump when it arrives.
//  - Width, Height: bindable pixels. Both 0 (default): the size of the image. One of them: the other follows, with the aspect ratio of the image.
//  - Enabled, Tooltip: see SimpleControl.h.
class Image_t final : public SimpleControl_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Image_t> &type)
    {
        type.Property("Source", &Image_t::_Source).Describe("The image (an ImageRef_t property of the ViewModel)");
        type.Property("Height", &Image_t::_Height).Describe("Pixels. 0: from Width and the aspect ratio, or the size of the image");
        DeclareCommon(type);
    }

  protected:
    void OnDraw(const DrawContext_t &context) override
    {
        const BindingContext_t &binding = context.Binding();
        const ImageRef_t image          = _Source.Get(binding);

        float width        = WidthOf(context);
        float height       = _Height.Get(binding);
        const float aspect = image.Width > 0.0f && image.Height > 0.0f ? image.Width / image.Height : 1.0f;
        if (width <= 0.0f && height <= 0.0f)
        {
            width  = image.Width;
            height = image.Height;
        }
        else if (width <= 0.0f)
        {
            width = height * aspect;
        }
        else if (height <= 0.0f)
        {
            height = width / aspect;
        }

        BeginItem(context);
        if (image.IsValid())
            ImGui::Image(ImTextureRef(image.Texture), ImVec2(width, height));
        else
            ImGui::Dummy(ImVec2(width, height));
        EndItem(context);
    }

  private:
    Bound_t<ImageRef_t> _Source;
    Bound_t<float> _Height;
};

} // namespace

void RegisterImage(ControlRegistry_t &registry)
{
    registry.Register<Image_t>("Image");
}

} // namespace OverlayUi::Details
