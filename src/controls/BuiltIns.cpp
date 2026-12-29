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

#include "BuiltIns.h"

#include <OverlayUi/ControlRegistry.h>

namespace OverlayUi::Details
{

void RegisterBuiltInControls(ControlRegistry_t &registry)
{
    // core.
    RegisterWindow(registry);
    RegisterStackPanel(registry);
    RegisterText(registry);

    // simple controls.
    RegisterButton(registry);
    RegisterCheckBox(registry);
    RegisterTextBox(registry);
    RegisterMultilineTextBox(registry);
    RegisterComboBox(registry);
    RegisterSlider(registry);
    RegisterProgressBar(registry);
    RegisterImage(registry);
    RegisterSvg(registry);
    RegisterSeparator(registry);
    RegisterSpacer(registry);

    // lists and templates.
    RegisterItemsControl(registry);
    RegisterListBox(registry);

    // layout and popups.
    RegisterGrid(registry);
    RegisterTabControl(registry);
    RegisterGroup(registry);
    RegisterCard(registry);
    RegisterTransition(registry);
    RegisterAvatar(registry);
    RegisterToggle(registry);
    RegisterScrollViewer(registry);
    RegisterPopup(registry);
    RegisterContextMenu(registry);

    // Custom.
    RegisterCustom(registry);
}

} // namespace OverlayUi::Details
