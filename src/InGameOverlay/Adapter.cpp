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

#include <OverlayUi/InGameOverlay/Adapter.h>

#include <OverlayUi/ImGui.h>

#include <cassert>
#include <limits>
#include <optional>
#include <utility>

namespace OverlayUi
{

namespace
{

// A texture of the hook. The destructor deletes the RendererResource_t (RendererResourcePtr_t), which needs the hook to exist.
class RendererImageResource_t final : public IImageResource_t
{
  public:
    explicit RendererImageResource_t(RendererResourcePtr_t resource)
        : _Resource(std::move(resource))
    {
    }

    uint64_t TextureId() override { return _Resource->GetResourceId(); }

  private:
    RendererResourcePtr_t _Resource;
};

uint32_t ToMicroseconds(std::chrono::microseconds duration)
{
    if (duration.count() <= 0)
        return 0;

    if (duration.count() >= static_cast<int64_t>((std::numeric_limits<uint32_t>::max)()))
        return (std::numeric_limits<uint32_t>::max)();

    return static_cast<uint32_t>(duration.count());
}

} // namespace

// Makes the textures of a hook. Created by Attach(), given to the ImageStore_t, taken back by Detach() after every texture was deleted.
class InGameOverlayPlatform_t::ResourceFactory_t final : public IImageResourceFactory_t
{
  public:
    explicit ResourceFactory_t(::InGameOverlay::RendererHook_t &hook)
        : _Hook(hook)
    {
    }

    std::unique_ptr<IImageResource_t> Create(const void *pixels, uint32_t width, uint32_t height) override
    {
        // The resource does not own the pixels: the image keeps them alive until the resource is deleted.
        RendererResourcePtr_t resource(_Hook.CreateAndAttachResource(pixels, width, height));
        if (!resource)
            return nullptr;

        return std::make_unique<RendererImageResource_t>(std::move(resource));
    }

  private:
    ::InGameOverlay::RendererHook_t &_Hook;
};

InGameOverlayPlatform_t::InGameOverlayPlatform_t(UiQueue_t &queue, InGameOverlayOptions_t options)
    : _Queue(queue)
    , _Options(std::move(options))
{
}

InGameOverlayPlatform_t::~InGameOverlayPlatform_t()
{
    assert(_Hook == nullptr && "InGameOverlayPlatform_t destroyed while attached: call Detach() and release the hook first");
}

// ----- IHostPlatform_t ---------------------------------------------------------------------------------------------------------------------

void InGameOverlayPlatform_t::OnOverlayOpenChanged(bool open)
{
    AssertInAnyUiQueue();

    if (_Hook != nullptr)
    {
        // The cursor: ImGui draws it while the overlay is open and leaves the one of the game alone otherwise. A frame has a context; so does
        // Close() when the renderer is going away (the context is destroyed after the Removing callback).
        if (ImGui::GetCurrentContext() != nullptr)
        {
            ImGuiIO &io = ImGui::GetIO();
            if (open)
            {
                io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
                io.MouseDrawCursor = true;
            }
            else
            {
                io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
                io.MouseDrawCursor = false;
            }
        }

        _Hook->HideAppInputs(open);
        _Hook->HideOverlayInputs(!open);
    }

    if (_Options.OnOpenChanged)
    {
        try
        {
            _Options.OnOpenChanged(open);
        }
        catch (...)
        {
            Details::ReportCurrentUiException();
        }
    }
}

std::string InGameOverlayPlatform_t::GetSettingsPath() const
{
    return _Options.SettingsPath;
}

std::chrono::steady_clock::time_point InGameOverlayPlatform_t::Now() const
{
    if (_Options.Clock)
        return _Options.Clock();

    return std::chrono::steady_clock::now();
}

void InGameOverlayPlatform_t::SetSettingsPath(std::string path)
{
    AssertInAnyUiQueue();

    _Options.SettingsPath = std::move(path);
}

// ----- Attach and detach -------------------------------------------------------------------------------------------------------------------

bool InGameOverlayPlatform_t::Attach(UiHost_t &host, ::InGameOverlay::RendererHook_t *hook, const InGameOverlayAttachOptions_t &options)
{
    assert(!IsInAnyUiQueue() && "Attach() waits for the frame: not from the queue");

    if (hook == nullptr || options.ToggleKeys.empty() || &host.Queue() != &_Queue)
        return false;

    // 1. Published with the frame held, before the hook can call anything.
    {
        FrameScope_t frame = _Queue.EnterFrame();

        if (_Hook != nullptr)
            return false;

        _Host           = &host;
        _Hook           = hook;
        _ToggleKeys     = options.ToggleKeys;
        _HookReady      = false;
        _ResourcesStale = false;
        _DrewSinceReady = false;
        _Factory        = std::make_unique<ResourceFactory_t>(*hook);

        if (_Options.Images != nullptr)
            _Options.Images->SetFactory(_Factory.get());

        _Attached.store(true, std::memory_order_release);
    }

    // 2. The hook is not started: nothing calls these yet. They stay bound to this object until the hook is released.
    hook->OverlayHookReady = [this](::InGameOverlay::OverlayHookState state) { _OnHookReady(state); };
    hook->OverlayProc      = [this]() { _OnOverlayProc(); };

    bool started = false;
    try
    {
        // The key combination runs on the window thread of the game: it only records a request.
        started = hook->StartHook([this]() { RequestToggle(); }, _ToggleKeys.data(), static_cast<int>(_ToggleKeys.size()), options.FontAtlas);
    }
    catch (...)
    {
        // Not an error of the library but of what is below it: reported, and treated as a failure to start.
        FrameScope_t frame = _Queue.EnterFrame();
        Details::ReportCurrentUiException();
    }

    if (!started)
    {
        // Nothing runs on the hook: undo step 1. The hook is left to the caller.
        Detach();
        return false;
    }

    return true;
}

void InGameOverlayPlatform_t::Detach()
{
    assert(!IsInAnyUiQueue() && "Detach() waits for the frame: not from the queue, not from the frame");

    // Waits for the frame or the callback in progress. Afterwards OverlayProc does nothing and no handler reaches the hook.
    FrameScope_t frame = _Queue.EnterFrame();

    if (_Hook == nullptr)
        return;

    _RequestTarget.store(nullptr, std::memory_order_release);
    _Attached.store(false, std::memory_order_release);

    // While the hook exists: a RendererResource_t calls it when it is deleted.
    _GiveBack();

    if (_Options.Images != nullptr)
        _Options.Images->SetFactory(nullptr);
    _Factory.reset();

    _Host           = nullptr;
    _Hook           = nullptr;
    _HookReady      = false;
    _ResourcesStale = false;
    _DrewSinceReady = false;
}

void InGameOverlayPlatform_t::_GiveBack()
{
    if (_Host != nullptr)
    {
        // The ImGui context exists as long as the renderer is ready. Before the first frame the settings were not loaded: saving would write nothing
        // over them.
        if (_HookReady && _DrewSinceReady)
            _Host->SaveSettings();

        // The platform gives the inputs back while the hook can still take them.
        _Host->Close(true);
    }

    if (_Options.Images != nullptr)
        _Options.Images->ReleaseResources();
}

// ----- Requests ----------------------------------------------------------------------------------------------------------------------------

void InGameOverlayPlatform_t::RequestOpen(bool open)
{
    if (UiHost_t *host = _RequestTarget.load(std::memory_order_acquire))
        host->RequestOpen(open);
}

InGameOverlayPlatform_t::FrameMetrics_t InGameOverlayPlatform_t::FrameMetrics()
{
    AssertInAnyUiQueue();
    const auto size = ImGui::GetIO().DisplaySize;
    return {size.x, size.y, ImGui::GetFontSize()};
}

void InGameOverlayPlatform_t::RequestToggle()
{
    if (UiHost_t *host = _RequestTarget.load(std::memory_order_acquire))
        host->RequestToggle();
}

// ----- The hook's callbacks ----------------------------------------------------------------------------------------------------------------

void InGameOverlayPlatform_t::_RunPendingOnly()
{
    _Queue.RunPending(ToMicroseconds(_Options.IdleBudget));
}

// Render thread, inside the Present of the game. Nothing may escape.
void InGameOverlayPlatform_t::_OnOverlayProc()
{
    try
    {
        FrameScope_t frame = _Queue.EnterFrame();

        if (_Hook == nullptr || _Host == nullptr || !_HookReady)
        {
            _RunPendingOnly();
            return;
        }

        ImageStore_t *images = _Options.Images;

        // Ready or Reset since the last frame: the textures are made again, by this frame, when the views ask for them.
        if (_ResourcesStale)
        {
            _ResourcesStale = false;
            if (images != nullptr)
                images->ReleaseResources();
        }

        std::optional<ImageStoreFrame_t> imagesFrame;
        if (images != nullptr)
            imagesFrame.emplace(*images);

        // Application callbacks are isolated: an error in legacy drawing must not prevent
        // the host from applying a close request and giving the inputs back to the game.
        const auto drawApplication = [](const std::function<void()> &draw)
        {
            try
            {
                if (draw)
                    draw();
            }
            catch (...)
            {
                Details::ReportCurrentUiException();
            }
        };
        drawApplication(_Options.BeforeFrame);
        const FrameStats_t stats = _Host->Frame();
        if (stats.Drawn)
        {
            _DrewSinceReady = true;
            drawApplication(_Options.AfterFrame);
        }
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
    }
}

// Render thread, or the thread that calls RendererHook_t::Release() (Removing). Records the state; the textures are made again by the frame.
void InGameOverlayPlatform_t::_OnHookReady(::InGameOverlay::OverlayHookState state)
{
    try
    {
        FrameScope_t frame = _Queue.EnterFrame();

        // Detached (or not attached yet): the hook of another life, nothing to do.
        if (_Hook == nullptr || _Host == nullptr)
            return;

        switch (state)
        {
            case ::InGameOverlay::OverlayHookState::Ready:
                _HookReady      = true;
                _ResourcesStale = true;
                _DrewSinceReady = false;
                _Host->OnImGuiContextChanged();
                _RequestTarget.store(_Host, std::memory_order_release);
                break;

            case ::InGameOverlay::OverlayHookState::Reset:
                // The hook dropped its render targets; Ready follows when it can draw again.
                _ResourcesStale = true;
                _DrewSinceReady = false;
                _Host->OnImGuiContextChanged();
                break;

            case ::InGameOverlay::OverlayHookState::Removing:
                // Before InGameOverlay destroys the ImGui context and the textures: the settings, the inputs, then our textures.
                _RequestTarget.store(nullptr, std::memory_order_release);
                _GiveBack();
                _HookReady      = false;
                _ResourcesStale = false;
                _DrewSinceReady = false;
                break;
        }
        if (_Options.OnHookStateChanged)
            _Options.OnHookStateChanged(state);
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
    }
}

} // namespace OverlayUi
