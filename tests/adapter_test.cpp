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

// The InGameOverlay adapter, driven by a fake RendererHook_t: no renderer, no hook of InGameOverlay, only its public interface. What it checks is the
// sequence of the lifecycle (who calls what, in which order, and what is alive when) observed with the real hooks.

#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include <OverlayUi/InGameOverlay/Adapter.h>
#include <OverlayUi/InGameOverlay/McpBinding.h>
#include <OverlayUi/Tools.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

// ----- The fake renderer ----------------------------------------------------------------------------------------------------------------------

class FakeHook_t;

class FakeResource_t final : public ::InGameOverlay::RendererResource_t
{
  public:
    FakeResource_t(FakeHook_t &hook, const void *data, uint32_t width, uint32_t height, uint64_t id);

    void Delete() override;
    bool IsLoaded() const override { return Calls >= 2; }
    bool HasAttachedResource() const override { return Data != nullptr; }
    uint64_t GetResourceId() override { return ++Calls >= 2 ? Id : 0; }
    uint32_t Width() const override { return W; }
    uint32_t Height() const override { return H; }
    void AttachResource(const void *data, uint32_t width, uint32_t height) override
    {
        Data = data;
        W    = width;
        H    = height;
    }
    void ClearAttachedResource() override { Data = nullptr; }
    void Unload(bool) override {}

    FakeHook_t &Hook;
    const void *Data;
    uint32_t W;
    uint32_t H;
    uint64_t Id;
    int Calls = 0;

  private:
    ~FakeResource_t() override = default;
};

// What InGameOverlay's hooks do, as far as the adapter can see: callbacks as public members, OverlayHookReady(Removing) sent synchronously by Release()
// when the hook is ready, resources that call their hook when they are deleted, no lock anywhere.
class FakeHook_t final : public ::InGameOverlay::RendererHook_t
{
  public:
    ~FakeHook_t() override = default;

    // ---- RendererHook_t
    void Release() override
    {
        Event("Release");
        if (LiveResources != 0)
            Event("ERROR Release with live resources");
        if (State == ::InGameOverlay::OverlayHookState::Ready)
        {
            // Like the destructor of a hook: Removing on the calling thread, before the context and the resources are destroyed.
            State = ::InGameOverlay::OverlayHookState::Removing;
            if (OverlayHookReady)
                OverlayHookReady(::InGameOverlay::OverlayHookState::Removing);
        }
        Released = true;
    }

    void SetScreenshotCallback(::InGameOverlay::ScreenshotCallback_t, void *) override {}

    bool StartHook(std::function<void()> keyCombinationCallback, ::InGameOverlay::ToggleKey toggleKeys[], int toggleKeysCount, void *imguiFontAtlas = nullptr) override
    {
        Event("StartHook");
        CallbacksSetAtStart = static_cast<bool>(OverlayProc) && static_cast<bool>(OverlayHookReady);
        KeyCallback         = std::move(keyCombinationCallback);
        Keys.assign(toggleKeys, toggleKeys + toggleKeysCount);
        FontAtlas = imguiFontAtlas;
        Started   = StartResult;
        return StartResult;
    }

    void HideAppInputs(bool hide) override { Event(hide ? "HideAppInputs(1)" : "HideAppInputs(0)"); }
    void HideOverlayInputs(bool hide) override { Event(hide ? "HideOverlayInputs(1)" : "HideOverlayInputs(0)"); }
    bool IsStarted() override { return Started; }
    const char *GetLibraryName() const override { return "fake"; }
    ::InGameOverlay::RendererHookType_t GetRendererHookType() const override { return ::InGameOverlay::RendererHookType_t::DirectX11; }
    uint32_t GetAutoLoadBatchSize() override { return 10; }
    void SetAutoLoadBatchSize(uint32_t) override {}

    ::InGameOverlay::RendererResource_t *CreateResource() override { return CreateAndAttachResource(nullptr, 0, 0); }

    ::InGameOverlay::RendererResource_t *CreateAndAttachResource(const void *data, uint32_t width, uint32_t height) override
    {
        if (Released)
            Event("ERROR CreateAndAttachResource after Release");
        if (FailResources)
            return nullptr;

        ++LiveResources;
        ++CreatedResources;
        Event("CreateResource");
        return new FakeResource_t(*this, data, width, height, 5000 + static_cast<uint64_t>(CreatedResources));
    }

    void TakeScreenshot(::InGameOverlay::ScreenshotType_t) override {}
    bool StartMcpServer(std::string const &, ::InGameOverlay::McpServerCallbacks_t callbacks = {}) override
    {
        McpCallbacks = callbacks;
        Event("McpStart");
        return true;
    }
    bool StartMcpServerWithTransport(::InGameOverlay::McpServerTransport_t, ::InGameOverlay::McpServerCallbacks_t callbacks = {}) override
    {
        McpCallbacks = callbacks;
        Event("McpTransport");
        return true;
    }
    bool PushMcpMessage(const char *, size_t) override
    {
        Event("McpPush");
        return true;
    }
    void StopMcpServer() override { Event("McpStop"); }
    bool AddMcpTool(::InGameOverlay::McpTool_t const &tool) override
    {
        McpNames.emplace_back(tool.Name);
        Event("McpAdd");
        return true;
    }
    bool RemoveMcpTool(const char *) override
    {
        Event("McpRemove");
        return true;
    }
    ::InGameOverlay::McpServerCallbacks_t McpCallbacks{};
    std::vector<std::string> McpNames;

    // ---- What the test does to the hook
    void SimulateReady()
    {
        State = ::InGameOverlay::OverlayHookState::Ready;
        Event("Ready");
        OverlayHookReady(::InGameOverlay::OverlayHookState::Ready);
    }

    void SimulateReset()
    {
        Event("Reset");
        OverlayHookReady(::InGameOverlay::OverlayHookState::Reset);
    }

    // The game released its device: the hook says so, and stays until it is released.
    void SimulateRemoving()
    {
        State = ::InGameOverlay::OverlayHookState::Removing;
        Event("Removing");
        OverlayHookReady(::InGameOverlay::OverlayHookState::Removing);
    }

    void Event(const std::string &text)
    {
        std::lock_guard<std::mutex> lock(EventsMutex);
        Events.push_back(text);
    }

    std::vector<std::string> GetEvents()
    {
        std::lock_guard<std::mutex> lock(EventsMutex);
        return Events;
    }

    size_t Count(const std::string &text)
    {
        std::lock_guard<std::mutex> lock(EventsMutex);
        size_t count = 0;
        for (const std::string &event : Events)
            count += event == text ? 1 : 0;
        return count;
    }

    // Position of the last event with this text, -1 when there is none.
    int LastIndexOf(const std::string &text)
    {
        std::lock_guard<std::mutex> lock(EventsMutex);
        int found = -1;
        for (size_t i = 0; i < Events.size(); ++i)
        {
            if (Events[i] == text)
                found = static_cast<int>(i);
        }
        return found;
    }

    std::mutex EventsMutex;
    std::vector<std::string> Events;
    std::atomic<int> LiveResources{0};
    std::atomic<int> CreatedResources{0};
    ::InGameOverlay::OverlayHookState State = ::InGameOverlay::OverlayHookState::Removing;
    bool StartResult                        = true;
    bool Started                            = false;
    bool Released                           = false;
    bool FailResources                      = false;
    bool CallbacksSetAtStart                = false;
    std::function<void()> KeyCallback;
    std::vector<::InGameOverlay::ToggleKey> Keys;
    void *FontAtlas = nullptr;
};

FakeResource_t::FakeResource_t(FakeHook_t &hook, const void *data, uint32_t width, uint32_t height, uint64_t id)
    : Hook(hook)
    , Data(data)
    , W(width)
    , H(height)
    , Id(id)
{
}

void FakeResource_t::Delete()
{
    if (Hook.Released)
        Hook.Event("ERROR DeleteResource after Release");
    Hook.Event("DeleteResource");
    --Hook.LiveResources;
    delete this;
}

// ----- The application side ----------------------------------------------------------------------------------------------------------------

std::shared_ptr<Image_t> g_Image;
ImageRef_t g_LastRef;
std::function<void()> g_OnProbeDraw;
std::atomic<int> g_ProbeDraws{0};

// A control that shows the image of the test, the way an Image control would.
class Probe_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Probe_t> &) {}

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        ++g_ProbeDraws;
        ImGui::TextUnformatted("probe");
        if (g_Image)
            g_LastRef = g_Image->Ref();
        if (g_OnProbeDraw)
            g_OnProbeDraw();
    }
};

const char *ViewJson = R"({"Type": "Window", "Name": "W", "Title": "T", "ShowWhen": "Always", "Content": {"Type": "Probe"}})";

std::string TempPath(const char *tag)
{
    return (std::filesystem::temp_directory_path() /
            (std::string("overlay_ui_adapter_test_") + tag + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".ini"))
        .generic_u8string();
}

// What the application builds, in the queue and in the order the adapter documents: the store, the platform, the host. Then it leaves the queue
// (Attach and Detach are not called from it).
struct Fixture_t
{
    explicit Fixture_t(InGameOverlayOptions_t options = {}, bool addView = true)
    {
        g_Image.reset();
        g_LastRef     = {};
        g_OnProbeDraw = nullptr;
        g_ProbeDraws  = 0;

        Queue.SetErrorCallback(&RecordError, &Errors);

        options.Images = &Images;
        if (!options.OnOpenChanged)
        {
            options.OnOpenChanged = [this](bool open)
            {
                Opens.push_back(open);
                if (OnOpenChangedProbe)
                    OnOpenChangedProbe(open);
            };
        }

        FrameScope_t frame = Queue.EnterFrame();
        Platform           = std::make_unique<InGameOverlayPlatform_t>(Queue, std::move(options));

        UiHostOptions_t hostOptions;
        hostOptions.Platform = Platform.get();
        Host                 = std::make_unique<UiHost_t>(Queue, hostOptions);
        CHECK(Host->Controls().Register<Probe_t>("Probe"));
        if (addView)
            CHECK(Host->AddView("V", ViewJson).Ok());
    }

    ~Fixture_t()
    {
        g_Image.reset();
        g_OnProbeDraw = nullptr;

        // Like EmuDeinit: detached and released before anything is destroyed, then the host, the platform, the store.
        Platform->Detach();
        FrameScope_t frame = Queue.EnterFrame();
        Host.reset();
        Platform.reset();
        ImagesOwner.reset();
    }

    // The game renders a frame: the hook calls OverlayProc inside the ImGui frame.
    void Present()
    {
        Context.RunFrame([&]() { Hook.OverlayProc(); });
    }

    bool Attach(const InGameOverlayAttachOptions_t &options = {}) { return Platform->Attach(*Host, &Hook, options); }

    // Attached and ready, as after the first Present of the game.
    void AttachAndReady()
    {
        CHECK(Attach());
        Hook.SimulateReady();
    }

    // The thread of the test enters the queue (as a frame would) to look at what belongs to it.
    FrameScope_t Hold() { return Queue.EnterFrame(); }

    // The store is used in the queue.
    std::shared_ptr<Image_t> AddImage(const std::shared_ptr<std::vector<uint8_t>> &pixels, uint32_t width = 2, uint32_t height = 2)
    {
        FrameScope_t frame = Hold();
        return Images.Add(pixels->data(), width, height, pixels);
    }

    std::vector<std::string> Errors; // Before the queue: outlives its callback.
    UiQueue_t Queue;
    ImGuiTestContext_t Context;
    std::unique_ptr<ImageStore_t> ImagesOwner = std::make_unique<ImageStore_t>(); // Destroyed in the queue, like the host.
    ImageStore_t &Images                      = *ImagesOwner;
    std::unique_ptr<InGameOverlayPlatform_t> Platform;
    std::unique_ptr<UiHost_t> Host;
    FakeHook_t Hook;
    std::vector<bool> Opens;
    std::function<void(bool)> OnOpenChangedProbe;
};

// ----- Attach ---------------------------------------------------------------------------------------------------------------------------------

void AttachSetsTheCallbacksThenStartsTheHook()
{
    Fixture_t f;
    CHECK(!f.Platform->IsAttached());

    InGameOverlayAttachOptions_t options;
    int atlas         = 0;
    options.FontAtlas = &atlas;
    CHECK(f.Attach(options));

    CHECK(f.Platform->IsAttached());
    CHECK(f.Hook.CallbacksSetAtStart); // The hook was not started when its callbacks were set.
    CHECK(f.Hook.Started);
    CHECK(f.Hook.FontAtlas == &atlas);
    CHECK((f.Hook.Keys == std::vector<::InGameOverlay::ToggleKey>{::InGameOverlay::ToggleKey::SHIFT, ::InGameOverlay::ToggleKey::F2}));
    CHECK(f.Hook.Count("Release") == 0); // The hook is the application's.
    CHECK(!f.Platform->IsReady());       // Until the hook says it is.

    f.Hook.SimulateReady();
    CHECK(f.Platform->IsReady());
}

void AttachRefusesWhatCannotWork()
{
    Fixture_t f;
    InGameOverlayAttachOptions_t noKeys;
    noKeys.ToggleKeys.clear();

    CHECK(!f.Platform->Attach(*f.Host, nullptr));
    CHECK(!f.Platform->Attach(*f.Host, &f.Hook, noKeys));
    CHECK(!f.Platform->IsAttached());
    CHECK(f.Hook.Count("StartHook") == 0);

    // A host on another queue.
    UiQueue_t otherQueue;
    std::unique_ptr<UiHost_t> other;
    {
        FrameScope_t frame = otherQueue.EnterFrame();
        other              = std::make_unique<UiHost_t>(otherQueue);
    }
    CHECK(!f.Platform->Attach(*other, &f.Hook));
    CHECK(f.Hook.Count("StartHook") == 0);
    {
        FrameScope_t frame = otherQueue.EnterFrame();
        other.reset();
    }

    CHECK(f.Attach());
    FakeHook_t second;
    CHECK(!f.Platform->Attach(*f.Host, &second)); // Already attached.
    CHECK(second.Count("StartHook") == 0);
    CHECK(f.Platform->IsAttached());
}

void AFailedStartHookLeavesNothingAttached()
{
    Fixture_t f;
    f.Hook.StartResult = false;
    auto pixels        = std::make_shared<std::vector<uint8_t>>(4, uint8_t{1});
    auto image         = f.AddImage(pixels, 1, 1);
    CHECK(image != nullptr);

    CHECK(!f.Attach());
    CHECK(!f.Platform->IsAttached());
    CHECK(!f.Platform->IsReady());
    CHECK(f.Hook.Count("Release") == 0); // Not released by the adapter: the caller does it.

    // The images have no factory: nothing shown, nothing created.
    {
        FrameScope_t frame = f.Hold();
        ImageStoreFrame_t imagesFrame(f.Images);
        CHECK(!image->Ref().IsValid());
    }
    CHECK(f.Hook.CreatedResources == 0);

    // The callbacks of the failed hook do nothing.
    f.Hook.SimulateReady();
    CHECK(!f.Platform->IsReady());
    f.Present();
    CHECK(g_ProbeDraws == 0);

    // And a hook that works can be attached after.
    FakeHook_t good;
    CHECK(f.Platform->Attach(*f.Host, &good));
    CHECK(f.Platform->IsAttached());
    f.Platform->Detach();
    good.Release();
}

// ----- Requests -----------------------------------------------------------------------------------------------------------------------------

void RequestsAreDroppedWhenNoRendererIsReady()
{
    Fixture_t f;

    // Not attached.
    f.Platform->RequestOpen(true);
    f.Platform->RequestToggle();
    CHECK(!f.Host->IsOpenRequested());

    // Attached, the hook is not ready.
    CHECK(f.Attach());
    f.Platform->RequestOpen(true);
    f.Hook.KeyCallback(); // The key combination of the hook.
    CHECK(!f.Host->IsOpenRequested());

    // Ready: accepted, applied by the frame.
    f.Hook.SimulateReady();
    f.Platform->RequestOpen(true);
    CHECK(f.Host->IsOpenRequested());
    f.Present();
    {
        FrameScope_t frame = f.Hold();
        CHECK(f.Host->IsOpen());
    }

    // The renderer goes away: dropped again, and the host is closed.
    f.Hook.SimulateRemoving();
    CHECK(!f.Platform->IsReady());
    f.Platform->RequestOpen(true);
    f.Platform->RequestToggle();
    CHECK(!f.Host->IsOpenRequested());
    {
        FrameScope_t frame = f.Hold();
        CHECK(!f.Host->IsOpen());
    }
}

void OpeningAndClosingGivesTheInputsAndTheCursor()
{
    Fixture_t f;
    f.AttachAndReady();

    f.Hook.KeyCallback(); // Toggle.
    f.Present();
    CHECK((f.Opens == std::vector<bool>{true}));
    CHECK(f.Hook.Count("HideAppInputs(1)") == 1);
    CHECK(f.Hook.Count("HideOverlayInputs(0)") == 1);
    CHECK(ImGui::GetIO().MouseDrawCursor);
    CHECK((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange) == 0);

    // A frame without change calls nothing.
    f.Present();
    CHECK(f.Hook.Count("HideAppInputs(1)") == 1);

    f.Platform->RequestOpen(false);
    f.Present();
    CHECK((f.Opens == std::vector<bool>{true, false}));
    CHECK(f.Hook.Count("HideAppInputs(0)") == 1);
    CHECK(f.Hook.Count("HideOverlayInputs(1)") == 1);
    CHECK(!ImGui::GetIO().MouseDrawCursor);
    CHECK((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange) != 0);
}

void AThrowingOpenCallbackIsReportedAndTheInputsAreStillGiven()
{
    InGameOverlayOptions_t options;
    options.OnOpenChanged = [](bool) { throw std::runtime_error("the application refused"); };
    Fixture_t f(std::move(options));
    f.AttachAndReady();

    f.Platform->RequestOpen(true);
    f.Present();

    CHECK(f.Hook.Count("HideAppInputs(1)") == 1);
    FrameScope_t frame = f.Hold();
    CHECK(f.Host->IsOpen());
    CHECK(std::count_if(f.Errors.begin(), f.Errors.end(), [](const std::string &e) { return e.find("the application refused") != std::string::npos; }) == 1);
}

// ----- The frame ----------------------------------------------------------------------------------------------------------------------------

void TheFrameDrawsTheViewsOnlyWhenTheRendererIsReady()
{
    Fixture_t f;

    std::atomic<int> ran{0};
    f.Queue.Post([&]() { ++ran; });
    CHECK(f.Attach());

    // Attached, not ready: the pending handlers still run (they must not starve), nothing is drawn.
    f.Present();
    CHECK(ran == 1);
    CHECK(g_ProbeDraws == 0);

    f.Queue.Post([&]() { ++ran; });
    f.Present();
    CHECK(ran == 2);
    CHECK(g_ProbeDraws == 0);

    f.Hook.SimulateReady();
    f.Present();
    CHECK(g_ProbeDraws == 1);

    // A handler posted by a view during the frame runs in the next one (UiHost_t).
    g_OnProbeDraw = [&]() { f.Queue.Post([&]() { ++ran; }); };
    f.Present();
    CHECK(ran == 2);
    f.Present();
    CHECK(ran == 3);
    g_OnProbeDraw = nullptr;

    // Removing (the game released its device): nothing is drawn.
    f.Hook.SimulateRemoving();
    const int draws = g_ProbeDraws;
    f.Present();
    CHECK(g_ProbeDraws == draws);

    // The game made a new device: ready again, drawn again.
    f.Hook.SimulateReady();
    f.Present();
    CHECK(g_ProbeDraws == draws + 1);
}

void ImagesAreMadeByTheFrameAndAgainAfterAReset()
{
    Fixture_t f;
    auto pixels = std::make_shared<std::vector<uint8_t>>(16, uint8_t{1});
    g_Image     = f.AddImage(pixels);
    CHECK(g_Image != nullptr);
    f.AttachAndReady();

    // Ready only recorded the state: nothing was created.
    CHECK(f.Hook.CreatedResources == 0);

    f.Present();
    CHECK(f.Hook.CreatedResources == 1);
    CHECK(f.Hook.LiveResources == 1);
    CHECK(!g_LastRef.IsValid()); // Not loaded yet.
    f.Present();
    CHECK(g_LastRef.IsValid());
    CHECK(g_LastRef.Texture == 5001);
    CHECK(g_LastRef.Width == 2.0f && g_LastRef.Height == 2.0f);

    // The hook is reset: the callback does not touch the resources...
    f.Hook.SimulateReset();
    CHECK(f.Hook.CreatedResources == 1);
    CHECK(f.Hook.LiveResources == 1);
    CHECK(f.Hook.Count("DeleteResource") == 0);

    // ...the frame does: it deletes the old one and the view makes a new one.
    f.Present();
    CHECK(f.Hook.Count("DeleteResource") == 1);
    CHECK(f.Hook.CreatedResources == 2);
    CHECK(f.Hook.LiveResources == 1);
    CHECK(f.Hook.LastIndexOf("DeleteResource") < f.Hook.LastIndexOf("CreateResource"));
    f.Present();
    CHECK(g_LastRef.IsValid());
    CHECK(g_LastRef.Texture == 5002);

    // Ready again (a new device): same.
    f.Hook.SimulateReady();
    CHECK(f.Hook.CreatedResources == 2);
    f.Present();
    CHECK(f.Hook.CreatedResources == 3);
    CHECK(f.Hook.LiveResources == 1);

    // The last reference of the image goes: its resource is deleted by the next frame, the pixels after it.
    std::weak_ptr<const void> watch = pixels;
    pixels.reset();
    g_Image.reset();
    CHECK(f.Hook.LiveResources == 1);
    CHECK(!watch.expired());
    f.Present();
    CHECK(f.Hook.LiveResources == 0);
    CHECK(watch.expired());
}

void AResourceThatCannotBeMadeGivesNoTextureAndNoCrash()
{
    Fixture_t f;
    auto pixels = std::make_shared<std::vector<uint8_t>>(16, uint8_t{1});
    g_Image     = f.AddImage(pixels);
    f.AttachAndReady();
    f.Hook.FailResources = true;

    f.Present();
    f.Present();
    CHECK(!g_LastRef.IsValid());
    CHECK(g_LastRef.Width == 2.0f);
    CHECK(f.Hook.LiveResources == 0);
}

// ----- Removing ------------------------------------------------------------------------------------------------------------------------------

void RemovingSavesTheSettingsThenClosesThenDeletesTheTextures()
{
    const std::string path = TempPath("removing");
    {
        InGameOverlayOptions_t options;
        options.SettingsPath = path;
        Fixture_t f(std::move(options));

        auto pixels = std::make_shared<std::vector<uint8_t>>(16, uint8_t{1});
        g_Image     = f.AddImage(pixels);
        f.AttachAndReady();

        f.Platform->RequestOpen(true);
        f.Present();
        f.Present();
        CHECK(f.Hook.LiveResources == 1);
        CHECK(f.Host->IsOpenRequested());
        std::filesystem::remove(path);

        // What is true when the platform is told the overlay closed: the settings are saved already, the textures still exist (the hook can take them).
        bool fileExisted     = false;
        int liveResources    = -1;
        f.OnOpenChangedProbe = [&](bool open)
        {
            if (!open)
            {
                fileExisted   = std::filesystem::exists(path);
                liveResources = f.Hook.LiveResources;
            }
        };

        f.Hook.SimulateRemoving();

        CHECK(fileExisted);
        CHECK(liveResources == 1);
        CHECK((f.Opens == std::vector<bool>{true, false}));
        CHECK(f.Hook.LiveResources == 0);
        CHECK(f.Hook.Count("HideAppInputs(0)") == 1);
        {
            FrameScope_t frame = f.Hold();
            CHECK(!f.Host->IsOpen());
        }
        // Still attached: the hook is ours to release.
        CHECK(f.Platform->IsAttached());
        CHECK(!f.Platform->IsReady());
    }
    std::filesystem::remove(path);
}

void RemovingBeforeTheFirstFrameDoesNotOverwriteTheSettings()
{
    const std::string path = TempPath("noframe");
    {
        std::ofstream file(path, std::ios::binary);
        file << "[Window][T###V/W]\nPos=321,123\nSize=260,190\n";
    }
    std::error_code ignored;
    const auto before = std::filesystem::file_size(path, ignored);

    {
        InGameOverlayOptions_t options;
        options.SettingsPath = path;
        Fixture_t f(std::move(options));
        f.AttachAndReady();

        // No frame ran since Ready: the settings were not loaded, saving would write an empty file over them.
        f.Hook.SimulateRemoving();
        CHECK(std::filesystem::file_size(path, ignored) == before);

        // After a frame, they are saved.
        f.Hook.SimulateReady();
        f.Present();
        std::filesystem::remove(path);
        f.Hook.SimulateRemoving();
        CHECK(std::filesystem::exists(path));
    }
    std::filesystem::remove(path);
}

// ----- Detach --------------------------------------------------------------------------------------------------------------------------------

void DetachGivesEverythingBackWhileTheHookExists()
{
    const std::string path = TempPath("detach");
    {
        InGameOverlayOptions_t options;
        options.SettingsPath = path;
        Fixture_t f(std::move(options));

        auto pixels = std::make_shared<std::vector<uint8_t>>(16, uint8_t{1});
        g_Image     = f.AddImage(pixels);
        f.AttachAndReady();
        f.Platform->RequestOpen(true);
        f.Present();
        f.Present();
        CHECK(f.Hook.LiveResources == 1);
        std::filesystem::remove(path);

        // A request waits for the next frame when the renderer goes away: it must not survive.
        f.Platform->RequestToggle();
        CHECK(f.Host->IsOpenRequested() == false); // (open, toggled: now asks to close)

        bool fileExisted     = false;
        int liveResources    = -1;
        f.OnOpenChangedProbe = [&](bool open)
        {
            if (!open)
            {
                fileExisted   = std::filesystem::exists(path);
                liveResources = f.Hook.LiveResources;
            }
        };

        f.Platform->Detach();

        CHECK(!f.Platform->IsAttached());
        CHECK(!f.Platform->IsReady());
        CHECK(fileExisted);                  // SaveSettings first,
        CHECK(liveResources == 1);           // then Close(true) with the textures still there,
        CHECK(f.Hook.LiveResources == 0);    // then the textures,
        CHECK(f.Hook.Count("Release") == 0); // and the hook is not released: it is the application's.
        CHECK((f.Opens == std::vector<bool>{true, false}));
        CHECK(f.Hook.Count("HideAppInputs(0)") == 1);
        CHECK(f.Hook.Count("HideOverlayInputs(1)") == 1);

        // The images stay: they have no texture, and no factory is left to make one.
        {
            FrameScope_t frame = f.Hold();
            CHECK(!f.Host->IsOpen());
            CHECK(!f.Host->IsOpenRequested());
            ImageStoreFrame_t imagesFrame(f.Images);
            CHECK(!g_Image->Ref().IsValid());
        }

        // The game keeps calling the hook until it is released: nothing of ours happens.
        const int draws = g_ProbeDraws;
        std::atomic<int> ran{0};
        f.Queue.Post([&]() { ++ran; });
        f.Present();
        CHECK(g_ProbeDraws == draws);
        CHECK(ran == 1); // The handlers still run.
        f.Hook.SimulateReset();
        f.Hook.SimulateReady();
        f.Present();
        CHECK(g_ProbeDraws == draws);
        CHECK(f.Hook.CreatedResources == 1);

        // The application releases the hook, with no lock held: Release sends Removing on this thread, which is ignored.
        const size_t opensBefore  = f.Opens.size();
        const size_t eventsBefore = f.Hook.GetEvents().size();
        f.Hook.Release();
        CHECK(f.Hook.Count("ERROR Release with live resources") == 0);
        CHECK(f.Opens.size() == opensBefore);
        const auto events = f.Hook.GetEvents();
        // Release, and the Removing it sent: no HideAppInputs, no DeleteResource.
        CHECK(events.size() == eventsBefore + 1);
        CHECK(f.Hook.Count("ERROR DeleteResource after Release") == 0);
        CHECK(f.Errors.empty());
    }
    std::filesystem::remove(path);
}

void DetachIsIdempotentAndHarmlessWhenNothingIsAttached()
{
    Fixture_t f;
    f.Platform->Detach();
    CHECK(!f.Platform->IsAttached());

    f.AttachAndReady();
    f.Platform->Detach();
    f.Platform->Detach();
    CHECK(!f.Platform->IsAttached());
    f.Hook.Release();

    // Attach again, to another hook.
    FakeHook_t second;
    CHECK(f.Platform->Attach(*f.Host, &second));
    second.SimulateReady();
    f.Present(); // The first hook's callbacks, now belong to the second hook's life: the first hook is released, nobody calls them.
    f.Platform->Detach();
    second.Release();
}

void DetachWaitsForTheFrameInProgress()
{
    Fixture_t f;
    auto pixels = std::make_shared<std::vector<uint8_t>>(16, uint8_t{1});
    g_Image     = f.AddImage(pixels);
    f.AttachAndReady();
    f.Present(); // One resource exists.
    CHECK(f.Hook.LiveResources == 1);

    std::mutex mutex;
    std::condition_variable condition;
    bool inFrame    = false;
    bool leaveFrame = false;
    std::atomic<bool> detached{false};
    std::atomic<int> liveInFrame{-1};

    // The render thread is inside the frame (a view is being drawn) and stays there until the test says so.
    g_OnProbeDraw = [&]()
    {
        std::unique_lock<std::mutex> lock(mutex);
        inFrame = true;
        condition.notify_all();
        condition.wait(lock, [&]() { return leaveFrame; });
        liveInFrame = f.Hook.LiveResources.load();
    };

    std::thread renderThread([&]() { f.Present(); });
    {
        std::unique_lock<std::mutex> lock(mutex);
        condition.wait(lock, [&]() { return inFrame; });
    }

    std::thread detachThread(
        [&]()
        {
            f.Platform->Detach();
            detached = true;
        });

    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(!detached); // Waits for the frame.
    CHECK(f.Hook.LiveResources == 1);

    {
        std::lock_guard<std::mutex> lock(mutex);
        leaveFrame = true;
    }
    condition.notify_all();

    renderThread.join();
    detachThread.join();

    CHECK(detached);
    CHECK(liveInFrame == 1); // The frame saw its resources: Detach did not delete them under its feet.
    CHECK(f.Hook.LiveResources == 0);
    CHECK(!f.Platform->IsAttached());
    g_OnProbeDraw = nullptr;
    f.Hook.Release();
    CHECK(f.Errors.empty());
}

} // namespace

// Application windows keep their frame and hook lifecycle during a gradual migration.
static void ApplicationCallbacksAreOrderedAndDetached()
{
    std::vector<std::string> events;
    InGameOverlayOptions_t options;
    options.BeforeFrame = [&]()
    {
        CHECK(IsInAnyUiQueue());
        events.push_back("before");
    };
    options.AfterFrame = [&]()
    {
        CHECK(IsInAnyUiQueue());
        events.push_back("after");
    };
    options.OnHookStateChanged = [&](::InGameOverlay::OverlayHookState)
    {
        CHECK(IsInAnyUiQueue());
        events.push_back("state");
    };
    Fixture_t f(options);
    CHECK(f.Attach());
    f.Present();
    CHECK(events.empty());
    f.Hook.SimulateReady();
    g_OnProbeDraw = [&]() { events.push_back("view"); };
    f.Present();
    CHECK(events == (std::vector<std::string>{"state", "before", "view", "after"}));
    f.Hook.SimulateReset();
    CHECK(events.back() == "state");
    f.Platform->Detach();
    const size_t count = events.size();
    f.Present();
    f.Hook.SimulateRemoving();
    CHECK(events.size() == count);
    CHECK(f.Errors.empty());
}

static void ApplicationCallbackFailureDoesNotSkipTheHost()
{
    InGameOverlayOptions_t options;
    options.BeforeFrame = []() { throw std::runtime_error("before frame"); };
    options.AfterFrame  = []() { throw std::runtime_error("after frame"); };
    Fixture_t f(options);
    f.AttachAndReady();
    f.Platform->RequestOpen(true);
    f.Present();
    CHECK(g_ProbeDraws == 1);
    CHECK(f.Errors.size() == 2);
    CHECK(f.Opens == (std::vector<bool>{true}));
    f.Platform->RequestOpen(false);
    f.Present();
    CHECK(f.Opens == (std::vector<bool>{true, false}));
    CHECK(f.Errors.size() == 4);
}

static void McpBindingPublishesAndStops()
{
    Fixture_t f;
    ToolRegistry_t registry;
    CHECK(registry.Add("test_tool", "test", "{\"type\":\"object\"}", [](std::string_view) { return ToolResult_t{true, "{}"}; }));
    {
        McpBinding_t binding(f.Hook, *f.Host, f.Queue, registry);
        CHECK(binding.Register());
        CHECK(f.Hook.McpNames == (std::vector<std::string>{"test_tool"}));
        CHECK(binding.StartWithTransport({}));
        CHECK(binding.PushMessage("{}", 2));
        CHECK(!f.Hook.McpCallbacks.IsOverlayVisible(f.Hook.McpCallbacks.UserParameter));
        f.Hook.McpCallbacks.SetOverlayVisible(true, f.Hook.McpCallbacks.UserParameter);
        CHECK(f.Hook.McpCallbacks.IsOverlayVisible(f.Hook.McpCallbacks.UserParameter));
    }
    CHECK(f.Hook.Count("McpRemove") == 1);
    CHECK(f.Hook.Count("McpStop") == 1);
}

int main()
{
    const TestCase_t tests[] = {
        TEST_CASE(McpBindingPublishesAndStops),
        TEST_CASE(ApplicationCallbacksAreOrderedAndDetached),
        TEST_CASE(ApplicationCallbackFailureDoesNotSkipTheHost),
        TEST_CASE(AttachSetsTheCallbacksThenStartsTheHook),
        TEST_CASE(AttachRefusesWhatCannotWork),
        TEST_CASE(AFailedStartHookLeavesNothingAttached),
        TEST_CASE(RequestsAreDroppedWhenNoRendererIsReady),
        TEST_CASE(OpeningAndClosingGivesTheInputsAndTheCursor),
        TEST_CASE(AThrowingOpenCallbackIsReportedAndTheInputsAreStillGiven),
        TEST_CASE(TheFrameDrawsTheViewsOnlyWhenTheRendererIsReady),
        TEST_CASE(ImagesAreMadeByTheFrameAndAgainAfterAReset),
        TEST_CASE(AResourceThatCannotBeMadeGivesNoTextureAndNoCrash),
        TEST_CASE(RemovingSavesTheSettingsThenClosesThenDeletesTheTextures),
        TEST_CASE(RemovingBeforeTheFirstFrameDoesNotOverwriteTheSettings),
        TEST_CASE(DetachGivesEverythingBackWhileTheHookExists),
        TEST_CASE(DetachIsIdempotentAndHarmlessWhenNothingIsAttached),
        TEST_CASE(DetachWaitsForTheFrameInProgress),
    };

    return RunTests("adapter_test", tests);
}
