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

#include "ImGuiTestContext.h"

#include <cassert>

namespace OverlayUi
{
namespace Tests
{

ImGuiTestContext_t::ImGuiTestContext_t(float width, float height)
    : _Context(nullptr)
    , _FrameCount(0)
    , _NextTextureId(1)
    , _LiveTextures(0)
    , _InFrame(false)
{
    IMGUI_CHECKVERSION();
    _Context = ImGui::CreateContext();
    ImGui::SetCurrentContext(_Context);

    ImGuiIO &io            = ImGui::GetIO();
    io.IniFilename         = nullptr;
    io.LogFilename         = nullptr;
    io.BackendPlatformName = "overlay_ui_test";
    io.BackendRendererName = "overlay_ui_test";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.DisplaySize = ImVec2(width, height);
    io.DeltaTime   = 1.0f / 60.0f;
}

ImGuiTestContext_t::~ImGuiTestContext_t()
{
    ImGui::SetCurrentContext(_Context);
    if (_InFrame)
        ImGui::EndFrame();

    ImGui::DestroyContext(_Context);
}

ImGuiContext *ImGuiTestContext_t::GetContext() const
{
    return _Context;
}

void ImGuiTestContext_t::SetDisplaySize(float width, float height)
{
    ImGui::SetCurrentContext(_Context);
    ImGui::GetIO().DisplaySize = ImVec2(width, height);
}

void ImGuiTestContext_t::NewFrame()
{
    assert(!_InFrame && "NewFrame() called twice without Render()");

    ImGui::SetCurrentContext(_Context);
    ImGui::NewFrame();
    _InFrame = true;
}

void ImGuiTestContext_t::Render()
{
    assert(_InFrame && "Render() called without NewFrame()");

    ImGui::SetCurrentContext(_Context);
    ImGui::Render();
    _InFrame = false;

    _ProcessTextureRequests();
    ++_FrameCount;
}

uint64_t ImGuiTestContext_t::GetFrameCount() const
{
    return _FrameCount;
}

size_t ImGuiTestContext_t::GetLiveTextureCount() const
{
    return _LiveTextures;
}

void ImGuiTestContext_t::_ProcessTextureRequests()
{
    for (ImTextureData *texture : ImGui::GetPlatformIO().Textures)
    {
        switch (texture->Status)
        {
            case ImTextureStatus_WantCreate:
                texture->SetTexID(static_cast<ImTextureID>(_NextTextureId++));
                texture->SetStatus(ImTextureStatus_OK);
                ++_LiveTextures;
                break;

            case ImTextureStatus_WantUpdates: texture->SetStatus(ImTextureStatus_OK); break;

            case ImTextureStatus_WantDestroy:
                texture->SetTexID(ImTextureID_Invalid);
                texture->SetStatus(ImTextureStatus_Destroyed);
                if (_LiveTextures > 0)
                    --_LiveTextures;
                break;

            default: break;
        }
    }
}

} // namespace Tests
} // namespace OverlayUi
