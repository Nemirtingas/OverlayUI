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

// Private header: Dear ImGui's internal API, for the error recovery around the drawing code of a control. Never included by a public header.
// OVERLAYUI_IMGUI_INTERNAL_HEADER may name it (the tests use <imgui_internal.h>); otherwise the header installed next to InGameOverlay's imgui.h is used,
// then <imgui_internal.h>.

#include <OverlayUi/ImGui.h>

#if defined(OVERLAYUI_IMGUI_INTERNAL_HEADER)
#include OVERLAYUI_IMGUI_INTERNAL_HEADER
#elif __has_include(<InGameOverlay/ImGui/imgui_internal.h>)
#include <InGameOverlay/ImGui/imgui_internal.h>
#else
#include <imgui_internal.h>
#endif
