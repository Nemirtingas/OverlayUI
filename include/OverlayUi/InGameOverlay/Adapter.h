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

// The adapter between a UiHost_t and an InGameOverlay RendererHook_t. Optional component (OVERLAYUI_WITH_INGAMEOVERLAY): the only place of the library
// that knows the headers of InGameOverlay. Nothing else of overlay_ui includes them, and ImageStore.h does not need this file.

#include <OverlayUi/HostPlatform.h>
#include <OverlayUi/ImageStore.h>
#include <OverlayUi/UiHost.h>
#include <OverlayUi/UiQueue.h>

#include <InGameOverlay/RendererHook.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// What it does
// ------------
// InGameOverlayPlatform_t is the IHostPlatform_t of an overlay that lives in a game through InGameOverlay, and the object that plugs a UiHost_t on a
// renderer hook:
//  - the platform: when the host opens or closes the overlay (OnOverlayOpenChanged), it takes the inputs of the game for the overlay or gives them back
//    (RendererHook_t::HideAppInputs / HideOverlayInputs) and shows or hides the ImGui cursor; it gives the host the path of the ImGui settings and the clock;
//  - Attach() sets the callbacks of the hook (OverlayProc = UiHost_t::Frame(), OverlayHookReady = the state of the renderer), starts the hook and gives the
//    ImageStore_t a factory of textures that works on it; Detach() undoes it;
//  - requests: RequestOpen() / RequestToggle() (any thread: the key combination of the hook, the application) are forwarded to the host, and dropped
//    when no renderer is ready (an overlay cannot open without one, and the request must not wait to open at a surprising moment).
//
// The application creates, in the queue and in this order: the ImageStore_t, the platform, the UiHost_t (UiHostOptions_t::Platform = the platform).
// It destroys them in the reverse order, after Detach() and after it has released the hook.
//
// Attach and detach: who calls what, on which thread
// --------------------------------------------------
// Attach(host, hook)        Any thread but a thread of the queue (not a handler, not the frame; asserted in Debug). Typically the renderer detection.
//                           1. with the frame held: records the host and the hook, gives the ImageStore_t its factory;
//                           2. frame released: sets hook->OverlayProc and hook->OverlayHookReady (the hook is not started, nothing calls them yet),
//                              then hook->StartHook(...). From now on the render thread may call both.
//                           When StartHook fails, undoes 1 and returns false; the hook is not released: that is up to the caller, with no lock held.
// OverlayProc               Render thread, inside the Present of the game. Takes the frame (EnterFrame, recursive), then, when attached and ready,
//                           ImageStoreFrame_t, then UiHost_t::Frame(). When it is not (detached, renderer not ready) it only runs the pending handlers.
// OverlayHookReady(state)   Render thread, or the thread that calls Release() (Removing). Takes the frame. It records the state and nothing else of the
//                           renderer: no texture is created or deleted here, the frame does it.
//                             Ready:    the renderer is ready: requests are accepted; the settings are loaded again by the next frame
//                                       (UiHost_t::OnImGuiContextChanged); the textures are made again by the next frame (ReleaseResources, then
//                                       Image_t::Ref() makes them when a view asks).
//                             Reset:    same, but requests are still accepted (Ready follows when the hook can draw again).
//                             Removing: the renderer is not ready, requests are refused; before InGameOverlay destroys the ImGui context: the settings
//                                       are saved (SaveSettings), the overlay is closed (Close(true): the platform gives the inputs back), then every
//                                       texture is deleted, while the hook still exists.
// Detach()                  Not from a thread of the queue, not from the frame, no lock held that the frame or a handler may wait for (asserted in Debug).
//                           Takes the frame, which waits for the frame in progress: afterwards OverlayProc does nothing and no handler reaches the hook.
//                           With the frame held and while the hook exists: saves the settings, closes the host (Close(true)), deletes every texture and
//                           takes the factory back from the ImageStore_t. Returns. The application then calls hook->Release() with no lock held (Release
//                           does not wait for a frame: it calls OverlayHookReady(Removing) on the calling thread, which the platform ignores once detached)
//                           and only then destroys the host and the platform: the callbacks of the hook are bound to the platform until the hook is released.
//
// Why Detach cannot be called from the queue: it waits for the frame, which the caller may hold; and Release() on the hook would run inside the Present
// that is drawing. Why it does not release the hook: the application owns it and decides when.
//
// Not fixable from here: InGameOverlay does not synchronise Release() with a Present that is running on another thread.

namespace OverlayUi
{

// Deletes a RendererResource_t: its destructor is protected, Delete() is the only way, and it must run before the hook is released.
struct RendererResourceDeleter_t
{
    void operator()(::InGameOverlay::RendererResource_t *resource) const noexcept
    {
        if (resource != nullptr)
            resource->Delete();
    }
};

// Owns a RendererResource_t. Null when empty.
using RendererResourcePtr_t = std::unique_ptr<::InGameOverlay::RendererResource_t, RendererResourceDeleter_t>;

struct InGameOverlayOptions_t
{
    // The ImGui settings file (UTF-8): window positions and sizes. Empty: none (IHostPlatform_t::GetSettingsPath).
    std::string SettingsPath;

    // Gets the factory of the textures of the hook while it is attached. Borrowed; must outlive the platform. Null: the images have no texture.
    ImageStore_t *Images = nullptr;

    // The clock of the application (IHostPlatform_t::Now). Null: the steady clock.
    std::function<std::chrono::steady_clock::time_point()> Clock;

    // Called after the platform did its part of an opening or closing, in the queue: in the frame, or by Close() when the overlay is closed because the
    // renderer goes away (Removing, Detach). The application notifies its own listeners from here. May be empty. An exception is reported and ignored.
    std::function<void(bool open)> OnOpenChanged;

    // How long the pending handlers are run by an OverlayProc that has no host to draw (detached, renderer not ready), so that they are not starved.
    std::chrono::microseconds IdleBudget = std::chrono::milliseconds(2);

    // Optional application drawing during an incremental migration. Called with the queue held,
    // inside the ImGui frame, before / after UiHost_t::Frame(). Never called after Detach.
    // These callbacks must not detach the platform or stop the queue. Exceptions are reported.
    std::function<void()> BeforeFrame;
    std::function<void()> AfterFrame;

    // Called with the queue held after the adapter has processed the hook state. Removing
    // still has a live ImGui context. Use it to invalidate application-owned renderer state;
    // recreate resources in BeforeFrame, never in this callback.
    std::function<void(::InGameOverlay::OverlayHookState)> OnHookStateChanged;
};

struct InGameOverlayAttachOptions_t
{
    // The key combination that toggles the overlay (hook->StartHook): all the keys together. InGameOverlay refuses to start without one. Default: Shift + F2.
    std::vector<::InGameOverlay::ToggleKey> ToggleKeys = {::InGameOverlay::ToggleKey::SHIFT, ::InGameOverlay::ToggleKey::F2};

    // The ImFontAtlas* the hook uses, or null for its own. Must outlive the hook.
    void *FontAtlas = nullptr;
};

class InGameOverlayPlatform_t final : public IHostPlatform_t
{
  public:
    // `queue` is the one of the host that will be attached; it must outlive the platform. Created in the queue, like the host.
    explicit InGameOverlayPlatform_t(UiQueue_t &queue, InGameOverlayOptions_t options = {});
    // Detach() must have been called (asserted in Debug), and the hook released: its callbacks are bound to this object.
    ~InGameOverlayPlatform_t() override;

    InGameOverlayPlatform_t(const InGameOverlayPlatform_t &)            = delete;
    InGameOverlayPlatform_t &operator=(const InGameOverlayPlatform_t &) = delete;

    // ----- IHostPlatform_t (UI queue) ---------------------------------------------------------------------------------------------------

    // Takes the inputs of the game for the overlay (open) or gives them back, and shows or hides the cursor of ImGui. Does nothing to a hook that is not
    // attached; then calls OnOpenChanged.
    void OnOverlayOpenChanged(bool open) override;
    std::string GetSettingsPath() const override;
    std::chrono::steady_clock::time_point Now() const override;

    // Changes the settings file. UI queue.
    void SetSettingsPath(std::string path);

    // ----- Attach and detach (see the top of this file) ---------------------------------------------------------------------------

    // Plugs `host` on `hook` and starts the hook. False when `hook` is null or `host` is on another queue, when something is already attached, when
    // there is no key combination, or when StartHook fails (nothing stays attached). The hook is never released by the platform.
    bool Attach(UiHost_t &host, ::InGameOverlay::RendererHook_t *hook, const InGameOverlayAttachOptions_t &options = {});

    // Unplugs the host from the hook; see the top of this file. Does nothing when nothing is attached.
    void Detach();

    // True from a successful Attach() to the end of Detach(). Any thread.
    bool IsAttached() const { return _Attached.load(std::memory_order_acquire); }

    // True while an attached renderer is ready (OverlayHookReady(Ready), not Removing since): the requests are accepted. Any thread.
    bool IsReady() const { return _RequestTarget.load(std::memory_order_acquire) != nullptr; }

    // ----- Requests (any thread) -----------------------------------------------------------------------------------------------

    // Asks the host to open or close the overlay: UiHost_t::RequestOpen. Dropped when no renderer is ready. Never waits for the frame.
    void RequestOpen(bool open);
    // UiHost_t::RequestToggle. Dropped when no renderer is ready. This is what the key combination calls.
    void RequestToggle();

    struct FrameMetrics_t
    {
        float Width, Height, FontSize;
    };
    // Current ImGui frame metrics; call only from a renderer frame.
    static FrameMetrics_t FrameMetrics();

  private:
    class ResourceFactory_t;

    void _OnOverlayProc();
    void _OnHookReady(::InGameOverlay::OverlayHookState state);
    // Frame held. Saves the settings if they were loaded, closes the host and deletes the textures, the hook still alive.
    void _GiveBack();
    void _RunPendingOnly();

    UiQueue_t &_Queue;
    InGameOverlayOptions_t _Options;

    // Any thread: what the requests go to. Set while an attached renderer is ready, null otherwise.
    std::atomic<UiHost_t *> _RequestTarget{nullptr};
    std::atomic<bool> _Attached{false};

    // UI queue (written with the frame held, read by the frame and the hook callbacks):
    UiHost_t *_Host                        = nullptr;
    ::InGameOverlay::RendererHook_t *_Hook = nullptr;
    std::unique_ptr<ResourceFactory_t> _Factory;
    std::vector<::InGameOverlay::ToggleKey> _ToggleKeys; // Kept: the hook may keep the pointer it was given.
    bool _HookReady      = false;
    bool _ResourcesStale = false; // Ready or Reset was seen: the next frame deletes the textures, they are made again when asked for.
    bool _DrewSinceReady = false; // A frame ran since Ready: the settings were loaded, saving them cannot overwrite them with nothing.
};

} // namespace OverlayUi
