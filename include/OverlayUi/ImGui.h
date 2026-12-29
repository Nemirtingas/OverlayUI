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

// The only place of the library that includes Dear ImGui.
// Hosts that do not ship InGameOverlay can point OVERLAYUI_IMGUI_HEADER at their own header, for example <imgui.h>.
// Use the angle bracket form: a quoted "imgui.h" is looked up in this directory first, where ImGui.h matches it on case-insensitive file systems.
#ifndef OVERLAYUI_IMGUI_HEADER
#define OVERLAYUI_IMGUI_HEADER <InGameOverlay/ImGui/imgui.h>
#endif

#include OVERLAYUI_IMGUI_HEADER
