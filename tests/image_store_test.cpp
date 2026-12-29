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

// ImageStore_t with a fake factory of resources: no InGameOverlay header, no renderer.

#include "ControlTestSupport.h"

#include <OverlayUi/ImageStore.h>

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

class FakeFactory_t;

// What the renderer would hold for one image: it keeps the pointer it was given, and looks at the pixels when it is deleted.
class FakeResource_t final : public IImageResource_t
{
  public:
    FakeResource_t(FakeFactory_t &factory, const void *pixels, uint32_t width, uint32_t height, std::weak_ptr<const void> watchedOwner, uint64_t id);
    ~FakeResource_t() override;

    uint64_t TextureId() override;

    FakeFactory_t &Factory;
    const void *Pixels;
    uint32_t Width;
    uint32_t Height;
    std::weak_ptr<const void> WatchedOwner; // What keeps the pixels alive, watched by the test.
    uint64_t Id;
    int LoadedAfter; // FakeFactory_t::LoadedAfter when the resource was made.
    int Calls = 0;
};

class FakeFactory_t final : public IImageResourceFactory_t
{
  public:
    std::unique_ptr<IImageResource_t> Create(const void *pixels, uint32_t width, uint32_t height) override
    {
        ++CreateCalls;
        if (ThrowOnCreate)
            throw std::runtime_error("no more texture memory");
        if (FailCreate)
            return nullptr;

        ++Live;
        auto resource = std::make_unique<FakeResource_t>(*this, pixels, width, height, Watched, NextId);
        NextId += 100;
        return resource;
    }

    int CreateCalls    = 0;
    int Live           = 0;
    int Deleted        = 0;
    bool FailCreate    = false;
    bool ThrowOnCreate = false;
    uint64_t NextId    = 1000;
    int LoadedAfter    = 2; // TextureId() returns 0 until it was asked that many times: the renderer loads a few frames later.

    // Set by the test before Create: the owner of the pixels the resource will check in its destructor.
    std::weak_ptr<const void> Watched;
    // For each deleted resource: were its pixels still alive? And which one it was, in the same order.
    std::vector<bool> PixelsAliveWhenDeleted;
    std::vector<uint64_t> DeletedIds;
};

FakeResource_t::FakeResource_t(FakeFactory_t &factory, const void *pixels, uint32_t width, uint32_t height, std::weak_ptr<const void> watchedOwner, uint64_t id)
    : Factory(factory)
    , Pixels(pixels)
    , Width(width)
    , Height(height)
    , WatchedOwner(std::move(watchedOwner))
    , Id(id)
    , LoadedAfter(factory.LoadedAfter)
{
}

FakeResource_t::~FakeResource_t()
{
    ++Factory.Deleted;
    --Factory.Live;
    Factory.PixelsAliveWhenDeleted.push_back(!WatchedOwner.expired());
    Factory.DeletedIds.push_back(Id);
}

uint64_t FakeResource_t::TextureId()
{
    ++Calls;
    return Calls >= LoadedAfter ? Id : 0;
}

using Pixels_t = std::vector<uint8_t>;

std::shared_ptr<Pixels_t> MakePixels(uint32_t width = 4, uint32_t height = 2)
{
    return std::make_shared<Pixels_t>(static_cast<size_t>(width) * height * 4, uint8_t{0x7f});
}

// A queue (the store asserts that it is used in one), a store and a fake renderer.
struct Fixture_t : QueueFixture_t
{
    Fixture_t() { Store.SetFactory(&Factory); }
    ~Fixture_t() { Store.SetFactory(nullptr); }

    // Adds an image whose pixels are held by the image only (the test keeps a weak pointer to them).
    std::shared_ptr<Image_t> AddImage(uint32_t width = 4, uint32_t height = 2, std::weak_ptr<const void> *watch = nullptr)
    {
        auto pixels = MakePixels(width, height);
        if (watch != nullptr)
            *watch = pixels;
        Factory.Watched = pixels;
        return Store.Add(pixels->data(), width, height, pixels);
    }

    FakeFactory_t Factory; // Outlives the store's use of it (declared before).
    ImageStore_t Store;
};

// ----- Creation is deferred to the frame ----------------------------------------------------------------------------------------------------

void AddCreatesNothingAndRefCreatesInTheFrame()
{
    Fixture_t f;
    auto image = f.AddImage(4, 2);

    CHECK(image != nullptr);
    CHECK(f.Store.ImageCount() == 1);
    CHECK(f.Factory.CreateCalls == 0);
    CHECK(!image->HasResource());

    // Outside a frame: the size, no texture, and still no resource.
    ImageRef_t outside = image->Ref();
    CHECK(!outside.IsValid());
    CHECK(outside.Width == 4.0f && outside.Height == 2.0f);
    CHECK(f.Factory.CreateCalls == 0);

    {
        ImageStoreFrame_t frame(f.Store);

        // The first ask creates the resource; the renderer has not loaded the texture yet.
        ImageRef_t first = image->Ref();
        CHECK(f.Factory.CreateCalls == 1);
        CHECK(image->HasResource());
        CHECK(!first.IsValid());
        CHECK(first.Width == 4.0f && first.Height == 2.0f);

        // A later frame (here, the next ask): loaded.
        ImageRef_t second = image->Ref();
        CHECK(second.IsValid());
        CHECK(second.Texture == 1000);
        CHECK(f.Factory.CreateCalls == 1); // Not created again.
    }

    // Outside a frame: the texture of the last one.
    CHECK(image->Ref().Texture == 1000);
    CHECK(f.Factory.CreateCalls == 1);
    CHECK(f.Store.ResourceCount() == 1);
}

void AnImageThatIsNeverShownCostsNoTexture()
{
    Fixture_t f;
    auto image = f.AddImage();
    {
        ImageStoreFrame_t frame(f.Store);
    }
    {
        ImageStoreFrame_t frame(f.Store);
    }
    CHECK(f.Factory.CreateCalls == 0);
    CHECK(f.Store.ResourceCount() == 0);
}

void ThePixelsAreGivenToTheResource()
{
    Fixture_t f;
    auto pixels = MakePixels(8, 3);
    auto image  = f.Store.Add(pixels->data(), 8, 3, pixels);

    struct Spy_t final : IImageResourceFactory_t
    {
        std::unique_ptr<IImageResource_t> Create(const void *p, uint32_t w, uint32_t h) override
        {
            Pixels = p;
            Width  = w;
            Height = h;
            return nullptr;
        }
        const void *Pixels = nullptr;
        uint32_t Width     = 0;
        uint32_t Height    = 0;
    } spy;

    f.Store.SetFactory(&spy);
    {
        ImageStoreFrame_t frame(f.Store);
        image->Ref();
    }
    CHECK(spy.Pixels == pixels->data());
    CHECK(spy.Width == 8 && spy.Height == 3);
    f.Store.SetFactory(&f.Factory);
}

void AddRefusesNoPixelsAndNoSize()
{
    Fixture_t f;
    auto pixels = MakePixels();
    CHECK(f.Store.Add(nullptr, 4, 2) == nullptr);
    CHECK(f.Store.Add(pixels->data(), 0, 2) == nullptr);
    CHECK(f.Store.Add(pixels->data(), 4, 0) == nullptr);
    CHECK(f.Store.ImageCount() == 0);
}

void WithoutFactoryTheImagesHaveNoTexture()
{
    QueueFixture_t q;
    ImageStore_t store;
    auto pixels = MakePixels();
    auto image  = store.Add(pixels->data(), 4, 2, pixels);

    ImageStoreFrame_t frame(store);
    ImageRef_t ref = image->Ref();
    CHECK(!ref.IsValid());
    CHECK(ref.Width == 4.0f);
    CHECK(!image->HasResource());
}

// ----- Reset: the resources are made again ---------------------------------------------------------------------------------------------------

void ResourcesAreMadeAgainAfterAReset()
{
    Fixture_t f;
    auto first  = f.AddImage();
    auto second = f.AddImage();

    {
        ImageStoreFrame_t frame(f.Store);
        first->Ref();
        first->Ref();
        second->Ref();
    }
    CHECK(f.Factory.CreateCalls == 2);
    CHECK(f.Factory.Live == 2);
    CHECK(first->Ref().Texture == 1000);

    // The renderer was reset: the adapter deletes the resources, the images stay.
    f.Store.ReleaseResources();
    CHECK(f.Factory.Live == 0);
    CHECK(f.Factory.Deleted == 2);
    CHECK(f.Store.ImageCount() == 2);
    CHECK(!first->HasResource());
    CHECK(!first->Ref().IsValid()); // The old texture is gone: no stale id outside a frame.

    // The next frame that asks makes them again, only the ones that are asked for.
    {
        ImageStoreFrame_t frame(f.Store);
        first->Ref();
        first->Ref();
        const ImageRef_t loaded = first->Ref();
        CHECK(loaded.IsValid());
        CHECK(loaded.Texture != 1000); // A new resource, a new texture.
    }
    CHECK(f.Factory.CreateCalls == 3);
    CHECK(f.Factory.Live == 1);
    CHECK(first->HasResource());
    CHECK(!second->HasResource());
}

void ReleaseResourcesDeletesBeforeThePixelsAreReleased()
{
    Fixture_t f;
    std::weak_ptr<const void> watch;
    auto image = f.AddImage(4, 2, &watch);
    {
        ImageStoreFrame_t frame(f.Store);
        image->Ref();
    }
    f.Store.ReleaseResources();

    CHECK(f.Factory.PixelsAliveWhenDeleted.size() == 1);
    CHECK(f.Factory.PixelsAliveWhenDeleted[0]); // Alive while the resource was deleted...
    CHECK(!watch.expired());                    // ...and still held by the image, which can make a new resource.
}

// ----- The last reference ----------------------------------------------------------------------------------------------------------------------

void TheLastReferenceHandsTheResourceToTheNextFrame()
{
    Fixture_t f;
    std::weak_ptr<const void> watch;
    auto image = f.AddImage(4, 2, &watch);
    auto other = image; // A ViewModel that holds it too.
    {
        ImageStoreFrame_t frame(f.Store);
        image->Ref();
    }
    CHECK(f.Factory.Live == 1);

    image.reset();
    CHECK(f.Factory.Live == 1); // Still referenced.
    CHECK(f.Store.ImageCount() == 1);

    // The last one goes outside a frame: the resource waits for the next one, with its pixels.
    other.reset();
    CHECK(f.Store.ImageCount() == 0);
    CHECK(f.Factory.Live == 1);
    CHECK(f.Factory.Deleted == 0);
    CHECK(f.Store.ResourceCount() == 1);
    CHECK(!watch.expired());

    f.Store.BeginFrame();
    CHECK(f.Factory.Live == 0);
    CHECK(f.Factory.Deleted == 1);
    CHECK(f.Factory.PixelsAliveWhenDeleted.size() == 1 && f.Factory.PixelsAliveWhenDeleted[0]);
    CHECK(watch.expired()); // The pixels were released after the resource.
    CHECK(f.Store.ResourceCount() == 0);
    f.Store.EndFrame();
}

void PixelsAreFreedOnlyAfterTheResourceWasDeleted()
{
    Fixture_t f;
    std::weak_ptr<const void> watch;
    auto image = f.AddImage(4, 2, &watch);
    {
        ImageStoreFrame_t frame(f.Store);
        image->Ref();
    }

    // The host dropped everything but the image: the image is what keeps the pixels alive.
    CHECK(!watch.expired());
    image.reset();
    CHECK(!watch.expired()); // The resource, waiting for the frame, still reads them.

    {
        ImageStoreFrame_t frame(f.Store);
    }
    CHECK(f.Factory.Deleted == 1);
    CHECK(f.Factory.PixelsAliveWhenDeleted.size() == 1 && f.Factory.PixelsAliveWhenDeleted[0]);
    CHECK(watch.expired());
}

void AnImageWithoutResourceReleasesItsPixelsAtOnce()
{
    Fixture_t f;
    std::weak_ptr<const void> watch;
    auto image = f.AddImage(4, 2, &watch);

    CHECK(!watch.expired());
    image.reset();
    CHECK(watch.expired());
    CHECK(f.Store.ImageCount() == 0);
    CHECK(f.Factory.Deleted == 0);
}

void TheLastReferenceMayBeDroppedByAnotherThread()
{
    Fixture_t f;
    std::weak_ptr<const void> watch;
    auto image = f.AddImage(4, 2, &watch);
    {
        ImageStoreFrame_t frame(f.Store);
        image->Ref();
    }

    f.Frame.Release(); // The thread of the test leaves the queue; the other thread does not need it.
    std::thread dropper([image = std::move(image)]() mutable { image.reset(); });
    dropper.join();
    f.Frame = f.Queue.EnterFrame();

    // The thread that dropped it did not touch the renderer.
    CHECK(f.Factory.Deleted == 0);
    CHECK(f.Store.ResourceCount() == 1);
    CHECK(!watch.expired());

    f.Store.BeginFrame();
    CHECK(f.Factory.Deleted == 1);
    CHECK(watch.expired());
    f.Store.EndFrame();
}

void ManyThreadsDropAndTheFrameDeletes()
{
    Fixture_t f;
    std::vector<std::shared_ptr<Image_t>> images;
    for (int i = 0; i < 64; ++i)
        images.push_back(f.AddImage());
    {
        ImageStoreFrame_t frame(f.Store);
        for (auto &image : images)
            image->Ref();
    }
    CHECK(f.Factory.Live == 64);

    f.Frame.Release();
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
    {
        std::vector<std::shared_ptr<Image_t>> mine;
        for (int i = 0; i < 16; ++i)
            mine.push_back(std::move(images[static_cast<size_t>(t * 16 + i)]));
        threads.emplace_back([mine = std::move(mine)]() mutable { mine.clear(); });
    }
    for (auto &thread : threads)
        thread.join();
    f.Frame = f.Queue.EnterFrame();

    CHECK(f.Factory.Deleted == 0);
    f.Store.BeginFrame();
    CHECK(f.Factory.Deleted == 64);
    CHECK(f.Factory.Live == 0);
    CHECK(f.Store.ImageCount() == 0);
    f.Store.EndFrame();
}

// ----- The factory ---------------------------------------------------------------------------------------------------------------------------------

void TakingTheFactoryBackDeletesEveryResource()
{
    Fixture_t f;
    std::weak_ptr<const void> watch;
    auto shown = f.AddImage(4, 2, &watch);
    {
        ImageStoreFrame_t frame(f.Store);
        shown->Ref();
    }
    auto doomed = f.AddImage(); // The fake resource watches the pixels of the last image added: one image at a time.
    {
        ImageStoreFrame_t frame(f.Store);
        doomed->Ref();
    }
    doomed.reset(); // Its resource waits for the next frame.
    CHECK(f.Factory.Live == 2);

    f.Store.SetFactory(nullptr); // The adapter detaches.
    CHECK(f.Factory.Live == 0);
    CHECK(f.Factory.Deleted == 2);
    CHECK(f.Store.ResourceCount() == 0);
    CHECK(f.Factory.PixelsAliveWhenDeleted.size() == 2);
    CHECK(f.Factory.PixelsAliveWhenDeleted[0] && f.Factory.PixelsAliveWhenDeleted[1]);

    // The image is still good, and has no texture.
    {
        ImageStoreFrame_t frame(f.Store);
        CHECK(!shown->Ref().IsValid());
        CHECK(!shown->HasResource());
    }
    CHECK(f.Factory.CreateCalls == 2);
    CHECK(!watch.expired());

    // Another renderer: the images are shown again.
    FakeFactory_t other;
    other.LoadedAfter = 1;
    f.Store.SetFactory(&other);
    {
        ImageStoreFrame_t frame(f.Store);
        CHECK(shown->Ref().Texture == 1000);
    }
    CHECK(other.CreateCalls == 1);
    f.Store.SetFactory(nullptr);
    CHECK(other.Live == 0);
    f.Store.SetFactory(&f.Factory); // The fixture takes it back at its end.
}

void ReplacingTheFactoryDeletesTheResourcesOfTheOldOne()
{
    Fixture_t f;
    auto image = f.AddImage();
    {
        ImageStoreFrame_t frame(f.Store);
        image->Ref();
    }
    CHECK(f.Factory.Live == 1);

    FakeFactory_t other;
    f.Store.SetFactory(&other);
    CHECK(f.Factory.Live == 0); // Deleted through the first renderer, which still exists.
    CHECK(!image->HasResource());

    f.Store.SetFactory(&f.Factory);
}

void ACreationThatFailsIsNotRetriedUntilTheNextRelease()
{
    Fixture_t f;
    f.Factory.FailCreate = true;
    auto image           = f.AddImage();

    for (int i = 0; i < 3; ++i)
    {
        ImageStoreFrame_t frame(f.Store);
        CHECK(!image->Ref().IsValid());
    }
    CHECK(f.Factory.CreateCalls == 1);
    CHECK(!image->HasResource());

    // After a reset the renderer may be able to.
    f.Factory.FailCreate = false;
    f.Store.ReleaseResources();
    {
        ImageStoreFrame_t frame(f.Store);
        image->Ref();
    }
    CHECK(f.Factory.CreateCalls == 2);
    CHECK(image->HasResource());
}

void AFactoryThatThrowsIsReportedAndNotPropagated()
{
    Fixture_t f;
    f.Factory.ThrowOnCreate = true;
    auto image              = f.AddImage();

    bool threw = false;
    try
    {
        ImageStoreFrame_t frame(f.Store);
        CHECK(!image->Ref().IsValid());
        CHECK(!image->Ref().IsValid());
    }
    catch (...)
    {
        threw = true;
    }
    CHECK(!threw);
    CHECK(f.Factory.CreateCalls == 1);
    CHECK(f.Count("no more texture memory") == 1);
    CHECK(!image->HasResource());
}

// ----- Frames and the end of the store ---------------------------------------------------------------------------------------------------------

void FramesNest()
{
    Fixture_t f;
    auto image = f.AddImage();

    ImageStoreFrame_t outer(f.Store);
    {
        ImageStoreFrame_t inner(f.Store);
    }
    // The outer frame is still on.
    image->Ref();
    CHECK(f.Factory.CreateCalls == 1);
}

void TheStoreEndsBeforeItsImages()
{
    Fixture_t f;
    std::weak_ptr<const void> watch;
    std::shared_ptr<Image_t> image;
    {
        ImageStore_t store;
        store.SetFactory(&f.Factory);
        auto pixels       = MakePixels();
        watch             = pixels;
        f.Factory.Watched = pixels;
        image             = store.Add(pixels->data(), 4, 2, pixels);
        {
            ImageStoreFrame_t frame(store);
            image->Ref();
        }
        CHECK(f.Factory.Live == 1);
    } // The store is destroyed with the factory still set: it deletes the resources, the renderer exists.

    CHECK(f.Factory.Live == 0);
    CHECK(f.Factory.Deleted == 1);
    CHECK(!watch.expired()); // The image outlives the store and keeps its pixels.
    CHECK(!image->HasResource());
    CHECK(!image->Ref().IsValid());
    CHECK(image->Ref().Width == 4.0f);

    image.reset();
    CHECK(watch.expired());
}

void ADroppedImageDoesNotDeleteThroughAFactoryThatIsGone()
{
    // The adapter detaches (SetFactory(nullptr)) and the hook is released; images dropped afterwards have no resource to hand over.
    Fixture_t f;
    auto image = f.AddImage();
    {
        ImageStoreFrame_t frame(f.Store);
        image->Ref();
    }
    f.Store.SetFactory(nullptr);
    CHECK(f.Factory.Live == 0);

    image.reset();
    {
        ImageStoreFrame_t frame(f.Store);
    }
    CHECK(f.Factory.Deleted == 1); // Deleted once, by SetFactory.
    f.Store.SetFactory(&f.Factory);
}

// ----- Replacing an image (ImageSlot_t) -----------------------------------------------------------------------------------------------------

// One frame of the store that draws the slot: the texture it gives.
uint64_t DrawSlot(Fixture_t &f, ImageSlot_t &slot)
{
    ImageStoreFrame_t frame(f.Store);
    return static_cast<uint64_t>(slot.Ref().Texture);
}

bool WasDeleted(const FakeFactory_t &factory, uint64_t id)
{
    for (uint64_t deleted : factory.DeletedIds)
        if (deleted == id)
            return true;
    return false;
}

// Were the pixels of resource `id` alive when it was deleted?
bool PixelsAliveAtDeletion(const FakeFactory_t &factory, uint64_t id)
{
    for (size_t i = 0; i < factory.DeletedIds.size(); ++i)
        if (factory.DeletedIds[i] == id)
            return factory.PixelsAliveWhenDeleted[i];
    return false;
}

// A slot whose image A (texture 1000) is loaded and shown.
void ShowFirstImage(Fixture_t &f, ImageSlot_t &slot, std::weak_ptr<const void> &pixelsA)
{
    slot = f.AddImage(4, 2, &pixelsA);
    CHECK(DrawSlot(f, slot) == 0); // The first image of an empty slot has nothing to keep: empty until it is loaded.
    CHECK(DrawSlot(f, slot) == 0);
    CHECK(DrawSlot(f, slot) == 1000);
    CHECK(!slot.IsSwapping());
}

void AReplacementKeepsTheOldTextureUntilTheNewOneIsLoaded()
{
    Fixture_t f;
    f.Factory.LoadedAfter = 3;
    ImageSlot_t slot;
    std::weak_ptr<const void> pixelsA, pixelsB;
    ShowFirstImage(f, slot, pixelsA);

    slot = f.AddImage(4, 2, &pixelsB);
    CHECK(slot.IsSwapping());
    // B (texture 1100) is created by the next frame and loaded at its third: A until then, never 0.
    CHECK(DrawSlot(f, slot) == 1000);
    CHECK(DrawSlot(f, slot) == 1000);
    CHECK(!WasDeleted(f.Factory, 1000) && !pixelsA.expired());
    CHECK(DrawSlot(f, slot) == 1100); // The switch.
    CHECK(!slot.IsSwapping());
    // A was drawn up to the frame before: its resource goes by the next frame of the store, its pixels after it.
    CHECK(!WasDeleted(f.Factory, 1000) && !pixelsA.expired());
    CHECK(DrawSlot(f, slot) == 1100);
    CHECK(WasDeleted(f.Factory, 1000) && PixelsAliveAtDeletion(f.Factory, 1000));
    CHECK(pixelsA.expired() && !pixelsB.expired());
    CHECK(f.Factory.Live == 1 && f.Store.ImageCount() == 1);
}

void AChainOfReplacementsKeepsTheFirstUntilTheLastIsLoaded()
{
    Fixture_t f;
    f.Factory.LoadedAfter = 3;
    ImageSlot_t slot;
    std::weak_ptr<const void> pixelsA, pixelsB, pixelsC;
    ShowFirstImage(f, slot, pixelsA);

    slot = f.AddImage(4, 2, &pixelsB);
    CHECK(DrawSlot(f, slot) == 1000); // B (1100) is made, not loaded.
    slot = f.AddImage(4, 2, &pixelsC);
    // B is dropped without ever being shown: deleted by the next frame, before its pixels. A stays until C (1200).
    CHECK(DrawSlot(f, slot) == 1000);
    CHECK(WasDeleted(f.Factory, 1100) && PixelsAliveAtDeletion(f.Factory, 1100) && pixelsB.expired());
    CHECK(!WasDeleted(f.Factory, 1000));
    CHECK(DrawSlot(f, slot) == 1000);
    CHECK(DrawSlot(f, slot) == 1200);
    CHECK(DrawSlot(f, slot) == 1200);
    CHECK(WasDeleted(f.Factory, 1000) && PixelsAliveAtDeletion(f.Factory, 1000) && pixelsA.expired());
    CHECK(f.Factory.Live == 1 && f.Store.ImageCount() == 1);

    // Back to the image on screen while a replacement loads: the replacement is dropped, the image stays.
    std::weak_ptr<const void> pixelsD;
    auto shown = slot.Image();
    slot       = f.AddImage(4, 2, &pixelsD);
    CHECK(DrawSlot(f, slot) == 1200);
    slot = shown;
    CHECK(!slot.IsSwapping());
    CHECK(DrawSlot(f, slot) == 1200);
    CHECK(pixelsD.expired() && f.Factory.Live == 1);
}

void AReplacementThatCannotBeMadeIsShownAtOnce()
{
    Fixture_t f;
    f.Factory.LoadedAfter = 1;
    ImageSlot_t slot;
    std::weak_ptr<const void> pixelsA, pixelsB;
    slot = f.AddImage(4, 2, &pixelsA);
    CHECK(DrawSlot(f, slot) == 1000);

    // The factory refuses the new image: the slot shows it (no texture) rather than a stale image, and the old one goes.
    f.Factory.FailCreate = true;
    slot                 = f.AddImage(4, 2, &pixelsB);
    CHECK(DrawSlot(f, slot) == 0);
    CHECK(slot.Image()->CreateFailed() && !slot.IsSwapping());
    CHECK(DrawSlot(f, slot) == 0);
    CHECK(WasDeleted(f.Factory, 1000) && PixelsAliveAtDeletion(f.Factory, 1000) && pixelsA.expired());

    // Same for a factory that throws.
    f.Factory.FailCreate = false;
    std::weak_ptr<const void> pixelsC, pixelsD;
    slot = f.AddImage(4, 2, &pixelsC);
    CHECK(DrawSlot(f, slot) == 1100);
    f.Factory.ThrowOnCreate = true;
    slot                    = f.AddImage(4, 2, &pixelsD);
    CHECK(DrawSlot(f, slot) == 0);
    CHECK(DrawSlot(f, slot) == 0);
    CHECK(WasDeleted(f.Factory, 1100) && pixelsC.expired());
}

void ATextureThatNeverArrivesKeepsTheOldImage()
{
    Fixture_t f;
    f.Factory.LoadedAfter = 1;
    ImageSlot_t slot;
    std::weak_ptr<const void> pixelsA, pixelsB, pixelsC;
    slot = f.AddImage(4, 2, &pixelsA);
    CHECK(DrawSlot(f, slot) == 1000);

    // The renderer never delivers B and never says it failed: A stays shown, and alive, as long as B is pending.
    f.Factory.LoadedAfter = 1000000;
    slot                  = f.AddImage(4, 2, &pixelsB);
    for (int i = 0; i < 20; ++i)
        CHECK(DrawSlot(f, slot) == 1000);
    CHECK(slot.IsSwapping() && !WasDeleted(f.Factory, 1000) && !pixelsA.expired());

    // A further replacement that loads ends it: B is dropped, then A once C is shown.
    f.Factory.LoadedAfter = 1;
    slot                  = f.AddImage(4, 2, &pixelsC);
    CHECK(DrawSlot(f, slot) == 1200);
    CHECK(DrawSlot(f, slot) == 1200);
    CHECK(WasDeleted(f.Factory, 1000) && WasDeleted(f.Factory, 1100) && pixelsA.expired() && pixelsB.expired());
    CHECK(f.Factory.Live == 1);
}

void ASlotAfterAResetOrWithoutFactoryDoesNotKeepTheOldImage()
{
    Fixture_t f;
    f.Factory.LoadedAfter = 3;
    ImageSlot_t slot;
    std::weak_ptr<const void> pixelsA, pixelsB;
    ShowFirstImage(f, slot, pixelsA);

    // A renderer reset: every resource is gone. The old image is not made again for nothing, the new one is shown at once and loads.
    slot = f.AddImage(4, 2, &pixelsB);
    f.Store.ReleaseResources();
    CHECK(f.Factory.Live == 0);
    const int created = f.Factory.CreateCalls;
    CHECK(DrawSlot(f, slot) == 0);
    CHECK(f.Factory.CreateCalls == created + 1 && !slot.IsSwapping());
    CHECK(DrawSlot(f, slot) == 0);
    CHECK(DrawSlot(f, slot) == 1100);
    CHECK(pixelsA.expired());

    // The factory taken back while a replacement is pending: nothing is drawn and nothing is kept for later; then null empties the slot.
    std::weak_ptr<const void> pixelsC;
    slot = f.AddImage(4, 2, &pixelsC);
    f.Store.SetFactory(nullptr);
    CHECK(DrawSlot(f, slot) == 0);
    CHECK(f.Factory.Live == 0 && !slot.IsSwapping());
    slot = nullptr;
    CHECK(!slot && DrawSlot(f, slot) == 0);
    CHECK(pixelsC.expired() && f.Store.ImageCount() == 0);
    f.Store.SetFactory(&f.Factory);
}

} // namespace

int main()
{
    const TestCase_t tests[] = {
        TEST_CASE(AddCreatesNothingAndRefCreatesInTheFrame),
        TEST_CASE(AnImageThatIsNeverShownCostsNoTexture),
        TEST_CASE(ThePixelsAreGivenToTheResource),
        TEST_CASE(AddRefusesNoPixelsAndNoSize),
        TEST_CASE(WithoutFactoryTheImagesHaveNoTexture),
        TEST_CASE(ResourcesAreMadeAgainAfterAReset),
        TEST_CASE(ReleaseResourcesDeletesBeforeThePixelsAreReleased),
        TEST_CASE(TheLastReferenceHandsTheResourceToTheNextFrame),
        TEST_CASE(PixelsAreFreedOnlyAfterTheResourceWasDeleted),
        TEST_CASE(AnImageWithoutResourceReleasesItsPixelsAtOnce),
        TEST_CASE(TheLastReferenceMayBeDroppedByAnotherThread),
        TEST_CASE(ManyThreadsDropAndTheFrameDeletes),
        TEST_CASE(TakingTheFactoryBackDeletesEveryResource),
        TEST_CASE(ReplacingTheFactoryDeletesTheResourcesOfTheOldOne),
        TEST_CASE(ACreationThatFailsIsNotRetriedUntilTheNextRelease),
        TEST_CASE(AFactoryThatThrowsIsReportedAndNotPropagated),
        TEST_CASE(FramesNest),
        TEST_CASE(TheStoreEndsBeforeItsImages),
        TEST_CASE(ADroppedImageDoesNotDeleteThroughAFactoryThatIsGone),
        TEST_CASE(AReplacementKeepsTheOldTextureUntilTheNewOneIsLoaded),
        TEST_CASE(AChainOfReplacementsKeepsTheFirstUntilTheLastIsLoaded),
        TEST_CASE(AReplacementThatCannotBeMadeIsShownAtOnce),
        TEST_CASE(ATextureThatNeverArrivesKeepsTheOldImage),
        TEST_CASE(ASlotAfterAResetOrWithoutFactoryDoesNotKeepTheOldImage),
    };

    return RunTests("image_store_test", tests);
}
