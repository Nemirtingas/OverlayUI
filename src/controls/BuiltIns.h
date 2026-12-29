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

// Private header: the controls of the library. Each control lives in its own source file (src/controls/<Name>.cpp: the class and its Register
// function) and is registered by RegisterBuiltInControls (BuiltIns.cpp). The declarations are grouped by slice, so that slices added in parallel
// touch different lines.

namespace OverlayUi
{
class ControlRegistry_t;
}

namespace OverlayUi::Details
{

// Called by the ControlRegistry_t constructor.
void RegisterBuiltInControls(ControlRegistry_t &registry);

// core.
void RegisterWindow(ControlRegistry_t &registry);
void RegisterStackPanel(ControlRegistry_t &registry);
void RegisterText(ControlRegistry_t &registry);

// simple controls.
void RegisterButton(ControlRegistry_t &registry);
void RegisterCheckBox(ControlRegistry_t &registry);
void RegisterTextBox(ControlRegistry_t &registry);
void RegisterMultilineTextBox(ControlRegistry_t &registry);
void RegisterComboBox(ControlRegistry_t &registry);
void RegisterSlider(ControlRegistry_t &registry);
void RegisterProgressBar(ControlRegistry_t &registry);
void RegisterImage(ControlRegistry_t &registry);
void RegisterSvg(ControlRegistry_t &registry);
void RegisterSeparator(ControlRegistry_t &registry);
void RegisterSpacer(ControlRegistry_t &registry);

// lists and templates.
void RegisterItemsControl(ControlRegistry_t &registry);
void RegisterListBox(ControlRegistry_t &registry);

// layout and popups.
void RegisterGrid(ControlRegistry_t &registry);
void RegisterTabControl(ControlRegistry_t &registry); // TabControl and TabItem.
void RegisterGroup(ControlRegistry_t &registry);
void RegisterCard(ControlRegistry_t &registry);
void RegisterTransition(ControlRegistry_t &registry);
void RegisterAvatar(ControlRegistry_t &registry);
void RegisterToggle(ControlRegistry_t &registry);
void RegisterScrollViewer(ControlRegistry_t &registry);
void RegisterPopup(ControlRegistry_t &registry);
void RegisterContextMenu(ControlRegistry_t &registry); // ContextMenu and MenuItem.

// Custom.
void RegisterCustom(ControlRegistry_t &registry);

} // namespace OverlayUi::Details
