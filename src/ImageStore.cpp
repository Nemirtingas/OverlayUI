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

#include <OverlayUi/ImageStore.h>

#include <OverlayUi/UiQueue.h>

#include <exception>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace OverlayUi
{

namespace Details
{

// A resource whose image was destroyed, waiting for the next frame to be deleted. The resource goes first, the pixels after: the renderer reads them
// until then.
struct RetiredImage_t
{
    std::shared_ptr<const void> Owner;
    std::unique_ptr<IImageResource_t> Resource;

    void Destroy()
    {
        Resource.reset();
        Owner.reset();
    }
};

// Shared by a store and its images. The mutex is a leaf: nothing of the host is called with it held but the factory and the resources, and the reports
// are made after it was released.
struct ImageStoreCore_t
{
    std::mutex Mutex;
    IImageResourceFactory_t *Factory = nullptr;
    int FrameDepth                   = 0;
    std::unordered_set<Image_t *> Images;
    std::vector<RetiredImage_t> Retired;
};

namespace
{

// What was taken from the images, to be destroyed with the mutex released.
struct Taken_t
{
    std::vector<std::unique_ptr<IImageResource_t>> Resources;
    std::vector<RetiredImage_t> Retired;

    void Destroy()
    {
        for (RetiredImage_t &retired : Retired)
            retired.Destroy();
        Retired.clear();
        Resources.clear();
    }
};

std::string CurrentExceptionText() noexcept
{
    try
    {
        throw;
    }
    catch (const std::exception &e)
    {
        return e.what();
    }
    catch (...)
    {
        return "unknown exception";
    }
}

} // namespace

} // namespace Details

using Details::ImageStoreCore_t;
using Details::RetiredImage_t;
using Details::Taken_t;

// ----- Image_t -----------------------------------------------------------------------------------------------------------------------------

Image_t::Image_t(std::shared_ptr<ImageStoreCore_t> core, const void *pixels, uint32_t width, uint32_t height, std::shared_ptr<const void> owner)
    : _Core(std::move(core))
    , _Pixels(pixels)
    , _Width(width)
    , _Height(height)
    , _Owner(std::move(owner))
{
}

Image_t::~Image_t()
{
    std::lock_guard<std::mutex> lock(_Core->Mutex);

    _Core->Images.erase(this);

    // The resource still reads the pixels: it leaves with them. Whoever deletes it (the next frame, ReleaseResources) does it before the pixels go.
    if (_Resource)
        _Core->Retired.push_back(RetiredImage_t{std::move(_Owner), std::move(_Resource)});
}

ImageRef_t Image_t::Ref()
{
    AssertInAnyUiQueue();

    ImageRef_t ref;
    ref.Width  = static_cast<float>(_Width);
    ref.Height = static_cast<float>(_Height);

    std::string error;
    {
        std::lock_guard<std::mutex> lock(_Core->Mutex);

        if (_Core->FrameDepth > 0 && _Core->Factory != nullptr)
        {
            try
            {
                if (!_Resource && !_CreateFailed)
                {
                    _Resource = _Core->Factory->Create(_Pixels, _Width, _Height);
                    if (!_Resource)
                        _CreateFailed = true;
                }

                if (_Resource)
                    _Texture = _Resource->TextureId();
            }
            catch (...)
            {
                error         = Details::CurrentExceptionText();
                _CreateFailed = true;
            }
        }

        ref.Texture = static_cast<ImTextureID>(_Texture);
    }

    if (!error.empty())
        ReportUiError(("ImageStore_t: the renderer failed to make or read a texture: " + error).c_str());

    return ref;
}

bool Image_t::HasResource() const
{
    std::lock_guard<std::mutex> lock(_Core->Mutex);
    return _Resource != nullptr;
}

bool Image_t::CreateFailed() const
{
    std::lock_guard<std::mutex> lock(_Core->Mutex);
    return _CreateFailed;
}

// ----- ImageSlot_t -------------------------------------------------------------------------------------------------------------------------

void ImageSlot_t::Set(std::shared_ptr<Image_t> image)
{
    AssertInAnyUiQueue();

    if (!image)
    {
        _Pending.reset();
        _Shown.reset();
        return;
    }
    if (image == _Shown)
    {
        // Back to the image on screen: the replacement that was loading is dropped.
        _Pending.reset();
        return;
    }
    // A replacement still loading is dropped for this one (its resource goes by the next frame); the image on screen stays.
    _Pending = std::move(image);
}

ImageRef_t ImageSlot_t::Ref()
{
    AssertInAnyUiQueue();

    if (_Pending)
    {
        // Asking the new image for its texture makes its resource in the frame, as usual.
        const ImageRef_t next = _Pending->Ref();
        // The old image stays only while it can still be drawn: it has a resource (none after a renderer reset, and it is not made again for nothing)
        // and that resource has its texture. A new image that cannot be made replaces it at once.
        if (!next.IsValid() && _Shown && !_Pending->CreateFailed() && _Shown->HasResource())
        {
            const ImageRef_t previous = _Shown->Ref();
            if (previous.IsValid())
                return previous;
        }
        // The switch: the old image is dropped, its resource is deleted by the next frame of the store (Image_t::~Image_t()), never while drawn here.
        _Shown = std::move(_Pending);
        return next;
    }
    return _Shown ? _Shown->Ref() : ImageRef_t();
}

// ----- ImageStore_t ------------------------------------------------------------------------------------------------------------------------

ImageStore_t::ImageStore_t()
    : _Core(std::make_shared<ImageStoreCore_t>())
{
}

ImageStore_t::~ImageStore_t()
{
    SetFactory(nullptr);
}

void ImageStore_t::_Release(bool changeFactory, IImageResourceFactory_t *factory)
{
    AssertInAnyUiQueue();

    Taken_t taken;
    {
        std::lock_guard<std::mutex> lock(_Core->Mutex);

        // The images give their resources up in the same critical section that changes the factory: an image that dies afterwards has none to hand over.
        for (Image_t *image : _Core->Images)
        {
            if (image->_Resource)
                taken.Resources.push_back(std::move(image->_Resource));
            image->_Texture      = 0;
            image->_CreateFailed = false;
        }

        taken.Retired.swap(_Core->Retired);

        if (changeFactory)
            _Core->Factory = factory;
    }

    // The renderer is called with the lock released. Resources first (the images keep their own pixels), then what the dead images left, pixels last.
    taken.Destroy();
}

void ImageStore_t::SetFactory(IImageResourceFactory_t *factory)
{
    _Release(true, factory);
}

void ImageStore_t::ReleaseResources()
{
    _Release(false, nullptr);
}

std::shared_ptr<Image_t> ImageStore_t::Add(const void *pixels, uint32_t width, uint32_t height, std::shared_ptr<const void> owner)
{
    AssertInAnyUiQueue();

    if (pixels == nullptr || width == 0 || height == 0)
        return nullptr;

    // Not make_shared: the constructor is private.
    std::shared_ptr<Image_t> image(new Image_t(_Core, pixels, width, height, std::move(owner)));

    std::lock_guard<std::mutex> lock(_Core->Mutex);
    _Core->Images.insert(image.get());
    return image;
}

void ImageStore_t::BeginFrame()
{
    AssertInAnyUiQueue();

    Taken_t taken;
    {
        std::lock_guard<std::mutex> lock(_Core->Mutex);
        ++_Core->FrameDepth;
        taken.Retired.swap(_Core->Retired);
    }

    // The images that were dropped since the last frame: their resources are deleted here, in the frame.
    taken.Destroy();
}

void ImageStore_t::EndFrame()
{
    std::lock_guard<std::mutex> lock(_Core->Mutex);

    if (_Core->FrameDepth > 0)
        --_Core->FrameDepth;
}

size_t ImageStore_t::ImageCount() const
{
    std::lock_guard<std::mutex> lock(_Core->Mutex);
    return _Core->Images.size();
}

size_t ImageStore_t::ResourceCount() const
{
    std::lock_guard<std::mutex> lock(_Core->Mutex);

    size_t count = _Core->Retired.size();
    for (const Image_t *image : _Core->Images)
        count += image->_Resource != nullptr ? 1 : 0;
    return count;
}

} // namespace OverlayUi
