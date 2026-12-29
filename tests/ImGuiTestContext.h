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

#include <OverlayUi/ImGui.h>

#include <cstddef>
#include <cstdint>

namespace OverlayUi
{
namespace Tests
{

// A Dear ImGui context without any renderer or platform backend, for tests.
//
// ImGui 1.92 needs a renderer that handles texture requests: the context declares ImGuiBackendFlags_RendererHasTextures and Render()
// acknowledges every texture request, so that fonts and images can be used as in the real overlay.
// The context is made current on construction and by every NewFrame(); only one instance should be used per thread at a time.
class ImGuiTestContext_t
{
  public:
    explicit ImGuiTestContext_t(float width = 1280.0f, float height = 720.0f);
    ~ImGuiTestContext_t();

    ImGuiTestContext_t(const ImGuiTestContext_t &)            = delete;
    ImGuiTestContext_t &operator=(const ImGuiTestContext_t &) = delete;

    ImGuiContext *GetContext() const;

    void SetDisplaySize(float width, float height);

    // Starts a frame. The previous frame must have been finished by Render().
    void NewFrame();

    // Ends the frame, builds the draw data and acknowledges the texture requests.
    void Render();

    // NewFrame(), then drawFrame(), then Render().
    template <typename F>
    void RunFrame(F &&drawFrame)
    {
        NewFrame();
        drawFrame();
        Render();
    }

    // Number of finished frames (calls to Render()).
    uint64_t GetFrameCount() const;

    // Number of textures created by the harness and not destroyed yet.
    size_t GetLiveTextureCount() const;

  private:
    void _ProcessTextureRequests();

    ImGuiContext *_Context;
    uint64_t _FrameCount;
    uint64_t _NextTextureId;
    size_t _LiveTextures;
    bool _InFrame;
};

} // namespace Tests
} // namespace OverlayUi
