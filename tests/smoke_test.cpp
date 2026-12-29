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

#include <cstdio>

// Opens an ImGui window for 3 frames. It checks nothing about the content: it fails only if ImGui asserts or crashes.
int main()
{
    OverlayUi::Tests::ImGuiTestContext_t context;

    for (int frame = 0; frame < 3; ++frame)
    {
        context.RunFrame(
            []()
            {
                ImGui::SetNextWindowPos(ImVec2(32.0f, 32.0f));
                ImGui::SetNextWindowSize(ImVec2(320.0f, 200.0f));
                if (ImGui::Begin("Smoke"))
                {
                    ImGui::TextUnformatted("overlay_ui smoke test");
                    ImGui::Button("Button");
                }
                ImGui::End();
            });
    }

    std::printf("smoke_test: %d frames, %zu live textures\n", static_cast<int>(context.GetFrameCount()), context.GetLiveTextureCount());
    return context.GetFrameCount() == 3 ? 0 : 1;
}
