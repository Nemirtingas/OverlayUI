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

// runtime_reload: OverlayUI in a plain Win32 / Direct3D 11 window.
//
//   overlay_ui_runtime_reload [watched folder] [themes folder]
//
// - The views of views/ are compiled into the binary (overlay_ui_embed_views) and loaded at start-up: the Embedded layer.
// - The watched folder (DiskViewSource_t) overrides them: <Id>.json is the Disk layer of the view <Id>, Styles.json the global style sheet. Save a
//   file and the window follows; a broken file is refused and the last good version stays.
// - The "Themes" window applies a sheet of the themes folder as the global sheet, without reloading anything.
// - The "View editor" window replaces a view by a document typed at runtime (the Runtime layer), or saves it to the watched folder.
// - The "UI diagnostics" window (the view of the library) counts the views and shows the last error.
// - The "SVG bindings" window shows two instances of the SVG source "machine" (svg/machine.svg, registered at start-up); the first one binds the
//   color and visibility of the lamp, the rotation of the needle and of the fan, and its width, to the "Machine" ViewModel.

#include "DemoViewModels.h"

#include <OverlayUi/DiagnosticsViewModel.h>
#include <OverlayUi/DiskViewSource.h>
#include <OverlayUi/EmbeddedViews.h>
#include <OverlayUi/ImageStore.h>
#include <OverlayUi/Log.h>
#include <OverlayUi/UiHost.h>
#include <OverlayUi/UiQueue.h>

#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <d3d11.h>
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

OVERLAYUI_DECLARE_EMBEDDED_VIEWS(Default)

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace
{

// ----- Direct3D 11 (as in the Dear ImGui examples) ----------------------------------------------------------------------------------------

ID3D11Device *g_Device                 = nullptr;
ID3D11DeviceContext *g_DeviceContext   = nullptr;
IDXGISwapChain *g_SwapChain            = nullptr;
ID3D11RenderTargetView *g_RenderTarget = nullptr;
UINT g_ResizeWidth                     = 0;
UINT g_ResizeHeight                    = 0;

void CreateRenderTarget()
{
    ID3D11Texture2D *backBuffer = nullptr;
    g_SwapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
    g_Device->CreateRenderTargetView(backBuffer, nullptr, &g_RenderTarget);
    backBuffer->Release();
}

void CleanupRenderTarget()
{
    if (g_RenderTarget != nullptr)
    {
        g_RenderTarget->Release();
        g_RenderTarget = nullptr;
    }
}

bool CreateDevice(HWND window)
{
    DXGI_SWAP_CHAIN_DESC desc               = {};
    desc.BufferCount                        = 2;
    desc.BufferDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BufferDesc.RefreshRate.Numerator   = 60;
    desc.BufferDesc.RefreshRate.Denominator = 1;
    desc.Flags                              = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    desc.BufferUsage                        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.OutputWindow                       = window;
    desc.SampleDesc.Count                   = 1;
    desc.Windowed                           = TRUE;
    desc.SwapEffect                         = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL level;
    HRESULT result =
        D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &desc, &g_SwapChain, &g_Device, &level, &g_DeviceContext);
    if (result == DXGI_ERROR_UNSUPPORTED) // No hardware device: the software rasterizer.
        result = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &desc, &g_SwapChain, &g_Device, &level, &g_DeviceContext);
    if (FAILED(result))
        return false;
    CreateRenderTarget();
    return true;
}

void CleanupDevice()
{
    CleanupRenderTarget();
    if (g_SwapChain != nullptr)
        g_SwapChain->Release();
    if (g_DeviceContext != nullptr)
        g_DeviceContext->Release();
    if (g_Device != nullptr)
        g_Device->Release();
}

LRESULT WINAPI WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(window, message, wParam, lParam))
        return true;

    switch (message)
    {
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED)
            {
                g_ResizeWidth  = LOWORD(lParam);
                g_ResizeHeight = HIWORD(lParam);
            }
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) // No ALT application menu.
                return 0;
            break;
        case WM_DESTROY: ::PostQuitMessage(0); return 0;
    }
    return ::DefWindowProcW(window, message, wParam, lParam);
}

// ----- Textures of the ImageStore_t (the `Svg` control) ----------------------------------------------------------------------------------

// A Direct3D 11 texture made from the RGBA pixels of an image. ImGui's DX11 backend takes the shader resource view as the texture id.
class D3D11Image_t final : public OverlayUi::IImageResource_t
{
  public:
    explicit D3D11Image_t(ID3D11ShaderResourceView *view)
        : _View(view)
    {
    }
    ~D3D11Image_t() override { _View->Release(); }

    uint64_t TextureId() override { return reinterpret_cast<uint64_t>(_View); }

  private:
    ID3D11ShaderResourceView *_View;
};

class D3D11ImageFactory_t final : public OverlayUi::IImageResourceFactory_t
{
  public:
    std::unique_ptr<OverlayUi::IImageResource_t> Create(const void *pixels, uint32_t width, uint32_t height) override
    {
        D3D11_TEXTURE2D_DESC description = {};
        description.Width                = width;
        description.Height               = height;
        description.MipLevels            = 1;
        description.ArraySize            = 1;
        description.Format               = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.SampleDesc.Count     = 1;
        description.Usage                = D3D11_USAGE_IMMUTABLE;
        description.BindFlags            = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data      = {pixels, width * 4u, 0};
        ID3D11Texture2D *texture         = nullptr;
        if (g_Device == nullptr || FAILED(g_Device->CreateTexture2D(&description, &data, &texture)))
            return nullptr;
        ID3D11ShaderResourceView *view = nullptr;
        const HRESULT result           = g_Device->CreateShaderResourceView(texture, nullptr, &view);
        texture->Release();
        if (FAILED(result))
            return nullptr;
        return std::make_unique<D3D11Image_t>(view);
    }
};

// ----- OverlayUI ------------------------------------------------------------------------------------------------------------------------

void PrintLog(OverlayUi::LogLevel_e level, const char *message, void *)
{
    static const char *const names[] = {"trace", "debug", "info", "warn", "error"};
    std::printf("[overlay_ui %s] %s\n", names[static_cast<int>(level)], message);
}

void PrintQueueError(const char *message, void *)
{
    std::printf("[ui queue] %s\n", message);
}

// Everything the UI needs, created and destroyed in the right order: the models outlive their registration, the host outlives the folder watcher,
// the queue outlives the host.
class Ui_t
{
  public:
    Ui_t(const std::filesystem::path &watchDirectory, const std::filesystem::path &themesDirectory, const std::filesystem::path &svgDirectory)
    {
        _Queue.SetErrorCallback(&PrintQueueError, nullptr);
        {
            // The host and its registries are used in the queue (the thread holds its execution lock).
            OverlayUi::FrameScope_t frame = _Queue.EnterFrame();
            _Images.SetFactory(&_ImageFactory);
            OverlayUi::UiHostOptions_t options;
            options.Images = &_Images;
            _Host          = std::make_unique<OverlayUi::UiHost_t>(_Queue, options);

            // The application reads its SVG files itself and registers their bytes: the views name them, they never read files.
            std::string machine;
            const std::filesystem::path machinePath = svgDirectory / "machine.svg";
            if (!Example::ReadFile(machinePath, machine))
                std::printf("cannot read %s\n", machinePath.string().c_str());
            const OverlayUi::SvgResult_t registered = _Host->Svgs().Register("machine", machine);
            if (!registered.Ok())
                std::printf("SVG refused: %s\n", registered.Message.c_str());

            _Machine = std::make_shared<Example::MachineViewModel_t>();
            _Host->ViewModels().Register("Machine", _Machine);
            _Demo        = std::make_shared<Example::DemoViewModel_t>();
            _Themes      = std::make_shared<Example::ThemesViewModel_t>(*_Host, themesDirectory);
            _Editor      = std::make_shared<Example::EditorViewModel_t>(*_Host, watchDirectory);
            _Diagnostics = std::make_shared<OverlayUi::DiagnosticsViewModel_t>(*_Host);
            _Host->ViewModels().Register("Demo", _Demo);
            _Host->ViewModels().Register("Themes", _Themes);
            _Host->ViewModels().Register("Editor", _Editor);
            _Host->ViewModels().Register("Diagnostics", _Diagnostics);

            for (const OverlayUi::EmbeddedView_t &view : OverlayUi::GetEmbeddedViews_Default().Views())
            {
                const OverlayUi::AddViewResult_t result = _Host->AddView(view.Name, std::string(view.Content));
                if (!result.Ok())
                    std::printf("embedded view %.*s refused:\n%s\n", static_cast<int>(view.Name.size()), view.Name.data(), result.ErrorText().c_str());
            }
            // The views that say nothing about ShowWhen (the diagnostics view of the library) are drawn while the overlay is open.
            _Host->RequestOpen(true);
        }

        // Outside the queue: the watcher loads what the folder already holds, then follows its changes (posted to the queue, run by the frames).
        std::error_code error;
        std::filesystem::create_directories(watchDirectory, error);
        _Watcher = std::make_unique<OverlayUi::DiskViewSource_t>(*_Host, _Queue, watchDirectory);
        std::printf("watched folder: %s\nthemes folder:  %s\n", watchDirectory.string().c_str(), themesDirectory.string().c_str());
    }

    ~Ui_t()
    {
        _Watcher->Stop();
        _Watcher.reset();
        OverlayUi::FrameScope_t frame = _Queue.EnterFrame();
        _Host.reset();
        // The textures are deleted while the device still exists (the application cleans it up after the UI).
        _Images.SetFactory(nullptr);
        _Machine.reset();
        _Demo.reset();
        _Themes.reset();
        _Editor.reset();
        _Diagnostics.reset();
    }

    // Render thread, inside the ImGui frame.
    void Frame()
    {
        OverlayUi::FrameScope_t frame = _Queue.EnterFrame();
        OverlayUi::ImageStoreFrame_t images(_Images); // Deletes the textures of dropped images, then lets the views create theirs.
        _Machine->Tick(ImGui::GetIO().DeltaTime);
        _Host->Frame();
    }

  private:
    OverlayUi::UiQueue_t _Queue;
    D3D11ImageFactory_t _ImageFactory;
    OverlayUi::ImageStore_t _Images; // Before the host, which borrows it.
    std::unique_ptr<OverlayUi::UiHost_t> _Host;
    std::shared_ptr<Example::MachineViewModel_t> _Machine;
    std::shared_ptr<Example::DemoViewModel_t> _Demo;
    std::shared_ptr<Example::ThemesViewModel_t> _Themes;
    std::shared_ptr<Example::EditorViewModel_t> _Editor;
    std::shared_ptr<OverlayUi::DiagnosticsViewModel_t> _Diagnostics;
    std::unique_ptr<OverlayUi::DiskViewSource_t> _Watcher;
};

} // namespace

int main(int argc, char **argv)
{
    const std::filesystem::path watchDirectory  = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path(OVERLAYUI_EXAMPLE_WATCH_DIR);
    const std::filesystem::path themesDirectory = argc > 2 ? std::filesystem::path(argv[2]) : std::filesystem::path(OVERLAYUI_EXAMPLE_THEMES_DIR);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    OverlayUi::SetLogCallback(&PrintLog, nullptr);

    ImGui_ImplWin32_EnableDpiAwareness();
    WNDCLASSEXW windowClass =
        {sizeof(windowClass), CS_CLASSDC, WindowProc, 0L, 0L, ::GetModuleHandleW(nullptr), nullptr, nullptr, nullptr, nullptr, L"OverlayUiRuntimeReload", nullptr};
    ::RegisterClassExW(&windowClass);
    HWND window =
        ::CreateWindowW(windowClass.lpszClassName, L"OverlayUI - runtime reload", WS_OVERLAPPEDWINDOW, 100, 100, 1280, 800, nullptr, nullptr, windowClass.hInstance, nullptr);
    if (!CreateDevice(window))
    {
        CleanupDevice();
        ::UnregisterClassW(windowClass.lpszClassName, windowClass.hInstance);
        std::printf("Direct3D 11 is not available\n");
        return 1;
    }
    ::ShowWindow(window, SW_SHOWDEFAULT);
    ::UpdateWindow(window);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui_ImplWin32_Init(window);
    ImGui_ImplDX11_Init(g_Device, g_DeviceContext);

    int exitCode = 0;
    {
        Ui_t ui(watchDirectory, themesDirectory, std::filesystem::path(OVERLAYUI_EXAMPLE_SVG_DIR));

        bool done = false;
        while (!done)
        {
            MSG message;
            while (::PeekMessageW(&message, nullptr, 0U, 0U, PM_REMOVE))
            {
                ::TranslateMessage(&message);
                ::DispatchMessageW(&message);
                if (message.message == WM_QUIT)
                    done = true;
            }
            if (done)
                break;

            if (g_ResizeWidth != 0 && g_ResizeHeight != 0)
            {
                CleanupRenderTarget();
                g_SwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
                g_ResizeWidth = g_ResizeHeight = 0;
                CreateRenderTarget();
            }

            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();
            ui.Frame();
            ImGui::Render();

            const float clear[4] = {0.10f, 0.11f, 0.13f, 1.00f};
            g_DeviceContext->OMSetRenderTargets(1, &g_RenderTarget, nullptr);
            g_DeviceContext->ClearRenderTargetView(g_RenderTarget, clear);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            g_SwapChain->Present(1, 0);
        }
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CleanupDevice();
    ::DestroyWindow(window);
    ::UnregisterClassW(windowClass.lpszClassName, windowClass.hInstance);
    OverlayUi::SetLogCallback(nullptr, nullptr);
    return exitCode;
}
