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

#include <OverlayUi/Value.h>

#include <cstddef>
#include <cstdint>
#include <memory>

// ImageStore_t: images for the views, whatever the renderer
// ----------------------------------------------------------
// The application gives pixels (RGBA, a pointer, a size and, when the pixels are not static, the shared owner that keeps them alive) and gets an
// Image_t. An Image_t gives an ImageRef_t (a texture id and a size) to bind to an `Image` control: `Property("Avatar", [image]() { return image->Ref(); })`,
// or, for an image that changes, through an ImageSlot_t (below).
//
// What this header does not know is the renderer: the textures are made by an IImageResourceFactory_t, which the adapter of the renderer provides while
// it is attached (OverlayUi/InGameOverlay/Adapter.h: InGameOverlayPlatform_t gives one that works on a RendererHook_t, and a test gives a fake one).
// This is the only reason the store is testable without InGameOverlay.
//
// Life of an image
// ----------------
//  - Add() records the pixels. Nothing touches the renderer: the image has no resource and Ref() gives a size and no texture (an invalid ImageRef_t).
//  - The resource is created in the frame, the first time Ref() is called there (ImageStoreFrame_t, below): an image that is never displayed never costs a
//    texture. The renderer loads the texture a few frames later, so Ref() gives texture 0 until it is ready, then the texture. A control must be able to
//    draw "no texture yet" (ImageRef_t::IsValid()).
//  - The resources are made again after the renderer was reset (ReleaseResources(), called by the adapter; the images stay and Ref() recreates the resource).
//  - The last reference to an Image_t (the host's shared_ptr, or a ViewModel's) destroys the image, and its resource with it: the resource is deleted in
//    the next frame (BeginFrame()), not by the thread that dropped the reference, because the renderer only accepts it from its own thread.
//  - The pixels are kept alive by the image until its resource is deleted: a renderer resource does not own the data it was given. The owner is released
//    after the resource, whichever way the resource ends (image destroyed, ReleaseResources(), SetFactory()).
//
// Replacing an image (ImageSlot_t)
// --------------------------------
// A new image has no texture for one frame or more (the renderer loads it after the frame that asked, later still for an asynchronous upload or a busy
// batch). Dropping the old image for the new one at once shows nothing meanwhile: the image blinks. A ViewModel whose image changes (an avatar, a
// raster) holds an ImageSlot_t instead of a shared_ptr<Image_t>: `Avatar = store.Add(...)` makes the new image pending, `Avatar.Ref()` keeps giving the
// old one until the new one has its texture, then gives the new one and drops the old one. The old resource is deleted by the usual path (the next
// BeginFrame(); a renderer defers the GPU release past the frames in flight), so a texture is never drawn after it was deleted, and its pixels live until
// then. Keeping the last texture id elsewhere would not be safe: the resource behind it is deleted with its image.
//  - The first image of an empty slot has nothing to keep: it is shown at once, with no texture until it is loaded.
//  - A replacement of a replacement that is still loading (A, then B, then C) drops B at once: A stays until C has its texture.
//  - A new image whose resource could not be made (the factory gave null or threw: Image_t::CreateFailed()) replaces the old one at once: the slot
//    shows what the application asked for, without texture, rather than a stale image. A texture the renderer never delivers without saying it failed
//    keeps the old image shown, for as long as the new one is pending (one extra image per slot, never more).
//  - After ReleaseResources() or SetFactory(), the old image has no resource any more: the new one is shown at once, the old one is not made again.
//  - Assigning null empties the slot at once.
//
// Threads
// -------
// UI queue (asserted in Debug), except the destructor of Image_t: the last reference may be dropped by any thread, which only hands the resource over to the
// next frame. The store has one leaf mutex (never held while calling the code of the host other than the factory and the resources, which take no lock
// of the library); it is what makes that possible.
//
// The renderer must outlive its resources: SetFactory(nullptr) and ReleaseResources() delete them, and they must run before the renderer is released
// (the adapter does it in Detach()).

namespace OverlayUi
{

// A texture of the renderer. Owned by the store: the destructor deletes the texture. Implemented by the adapter of the renderer.
class IImageResource_t
{
  public:
    virtual ~IImageResource_t() = default;

    // The texture to give to ImGui, 0 while it is not loaded. Frame only: the renderer starts loading the texture when it is asked for the first time.
    virtual uint64_t TextureId() = 0;
};

// Makes the textures. Implemented by the adapter of the renderer; borrowed by the store (ImageStore_t::SetFactory).
class IImageResourceFactory_t
{
  public:
    virtual ~IImageResourceFactory_t() = default;

    // A resource that will show `width` x `height` RGBA pixels. The resource does not copy them: they stay valid until it is deleted. Frame only.
    // Null when the renderer cannot make one (the image then has no texture until the next ReleaseResources()).
    virtual std::unique_ptr<IImageResource_t> Create(const void *pixels, uint32_t width, uint32_t height) = 0;
};

class ImageStore_t;

namespace Details
{

// Opaque, implemented by the library: what an image shares with its store.
struct ImageStoreCore_t;

} // namespace Details

// An image of the store. Hold it for as long as the image is shown. Created by ImageStore_t::Add().
class Image_t
{
  public:
    // Any thread. Hands the resource, if there is one, over to the next frame of the store.
    ~Image_t();

    Image_t(const Image_t &)            = delete;
    Image_t &operator=(const Image_t &) = delete;

    // The texture and the size of the image. UI queue.
    // Inside a frame of the store, creates the resource when there is none and asks it for its texture: the texture is 0 until the renderer has loaded it.
    // Outside a frame, or without factory, gives the texture of the last frame (0 if there was none). The size is the one of the pixels, always.
    ImageRef_t Ref();

    uint32_t Width() const { return _Width; }
    uint32_t Height() const { return _Height; }

    // True when the image has a resource (created, not deleted since). For the tests and the diagnostics.
    bool HasResource() const;

    // True when the factory could not make its resource (it gave null or threw): it is not tried again until the next ReleaseResources() or
    // SetFactory(). Any thread.
    bool CreateFailed() const;

  private:
    friend class ImageStore_t;

    Image_t(std::shared_ptr<Details::ImageStoreCore_t> core, const void *pixels, uint32_t width, uint32_t height, std::shared_ptr<const void> owner);

    std::shared_ptr<Details::ImageStoreCore_t> _Core; // Never null.
    const void *_Pixels = nullptr;
    uint32_t _Width     = 0;
    uint32_t _Height    = 0;

    // Guarded by the mutex of the core:
    std::shared_ptr<const void> _Owner;
    std::unique_ptr<IImageResource_t> _Resource;
    uint64_t _Texture  = 0;
    bool _CreateFailed = false;
};

// An image property whose image changes, without blinking (see "Replacing an image" above). UI queue, like Image_t::Ref().
//
//     ImageSlot_t Avatar;                                    // in the ViewModel
//     Property("Avatar", [this] { return Avatar.Ref(); });
//     Avatar = store.Add(pixels, width, height, owner);     // later, on the UI queue: the old avatar stays until this one is loaded
class ImageSlot_t
{
  public:
    ImageSlot_t() = default;
    ImageSlot_t(std::shared_ptr<Image_t> image) { Set(std::move(image)); }

    ImageSlot_t(const ImageSlot_t &)            = delete;
    ImageSlot_t &operator=(const ImageSlot_t &) = delete;
    ImageSlot_t(ImageSlot_t &&)                 = default;
    ImageSlot_t &operator=(ImageSlot_t &&)      = default;

    ImageSlot_t &operator=(std::shared_ptr<Image_t> image)
    {
        Set(std::move(image));
        return *this;
    }

    // Makes `image` the image of the slot. Null empties the slot at once. The image already shown, or already pending, changes nothing else.
    void Set(std::shared_ptr<Image_t> image);
    void Reset() { Set(nullptr); }

    // The texture and the size to draw: the new image once it has its texture, the previous one until then. Switches in the frame of the store
    // (Image_t::Ref()): the previous image is dropped at the switch.
    ImageRef_t Ref();

    // The image the application gave last (pending or shown); null when the slot is empty.
    const std::shared_ptr<Image_t> &Image() const { return _Pending ? _Pending : _Shown; }
    explicit operator bool() const { return _Pending != nullptr || _Shown != nullptr; }
    // True while a new image waits for its texture and the previous one is still shown. For the tests.
    bool IsSwapping() const { return _Pending != nullptr; }

  private:
    std::shared_ptr<Image_t> _Shown;
    std::shared_ptr<Image_t> _Pending;
};

class ImageStore_t
{
  public:
    // No factory: the images have no texture.
    ImageStore_t();
    // Deletes the resources that are still alive, like SetFactory(nullptr): the renderer must still exist. The images that outlive the store stay valid and
    // have no texture.
    ~ImageStore_t();

    ImageStore_t(const ImageStore_t &)            = delete;
    ImageStore_t &operator=(const ImageStore_t &) = delete;

    // The adapter of the renderer gives its factory when it attaches (null when it detaches). Every resource of the previous factory is deleted first, in
    // the calling thread (ReleaseResources()), so the previous renderer must still exist. `factory` is borrowed: it must outlive its use. UI queue.
    void SetFactory(IImageResourceFactory_t *factory);

    // Records an image. `pixels` is `width` x `height` RGBA (4 bytes per pixel) and stays valid for as long as the image lives, or as long as `owner`
    // does: the image keeps `owner` alive until its resource is deleted. Null when there are no pixels or no size. UI queue.
    std::shared_ptr<Image_t> Add(const void *pixels, uint32_t width, uint32_t height, std::shared_ptr<const void> owner = {});

    // The frame of the store (use ImageStoreFrame_t): the resources of the images that were destroyed are deleted, then Image_t::Ref() creates and
    // reads textures until EndFrame(). Calls nest. Render thread, with the execution lock of the queue.
    void BeginFrame();
    void EndFrame();

    // Deletes every resource, the images stay: the next frame that asks for them makes them again. For a renderer that was reset. The renderer must
    // still exist. UI queue, preferably in the frame (the renderer only accepts it from its own thread).
    void ReleaseResources();

    // The images that are alive, and the resources that exist (those of the images and those waiting for the next frame). For the tests.
    size_t ImageCount() const;
    size_t ResourceCount() const;

  private:
    // Deletes every resource (those of the images and those waiting for a frame); sets the factory too when `changeFactory`.
    void _Release(bool changeFactory, IImageResourceFactory_t *factory);

    std::shared_ptr<Details::ImageStoreCore_t> _Core;
};

// BeginFrame() for the lifetime of the scope.
class ImageStoreFrame_t
{
  public:
    explicit ImageStoreFrame_t(ImageStore_t &store)
        : _Store(store)
    {
        _Store.BeginFrame();
    }
    ~ImageStoreFrame_t() { _Store.EndFrame(); }

    ImageStoreFrame_t(const ImageStoreFrame_t &)            = delete;
    ImageStoreFrame_t &operator=(const ImageStoreFrame_t &) = delete;

  private:
    ImageStore_t &_Store;
};

} // namespace OverlayUi
