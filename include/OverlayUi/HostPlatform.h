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

#include <chrono>
#include <string>

// What the application provides to a UiHost_t (UiHost.h): the few things that belong to the program that hosts the overlay and that the library
// cannot know. A UiHost_t borrows its platform (it must outlive the host) and calls it in the UI queue only, from Frame() or from the methods
// documented on UiHost_t. The platform never calls ImGui for the library and does not need to be thread safe.
//
// An exception thrown by a method is caught by the host, reported with ReportUiError and otherwise ignored (a throwing GetSettingsPath is read as
// "no file", a throwing OnOverlayOpenChanged does not undo the change).

namespace OverlayUi
{

class IHostPlatform_t
{
  public:
    virtual ~IHostPlatform_t() = default;

    // The overlay opened (true) or closed (false). Called by the frame, once per effective change of the applied state (never for a request that
    // changes nothing), after the state changed and, on a closing, after the settings were saved. This is where the application captures the input
    // of the game for the overlay and gives it back (hide the inputs of the game / of the overlay, show the cursor...).
    virtual void OnOverlayOpenChanged(bool open) = 0;

    // The file that holds the ImGui settings (window positions and sizes), UTF-8. Empty: the settings are neither loaded nor saved and ImGui's own
    // `IniFilename` is left alone. Otherwise the host loads it when it first sees an ImGui context, and saves it when the overlay closes
    // (UiHost_t::SaveSettings); it sets `IniFilename` to null so that ImGui does not write it by itself.
    virtual std::string GetSettingsPath() const = 0;

    // The clock of the application: monotonic, in whatever epoch. The ViewModels that animate (the fade of a notification) read it through
    // UiHost_t::Now() instead of the system clock, so that a test can drive time.
    virtual std::chrono::steady_clock::time_point Now() const = 0;
};

// The platform that does nothing: no input to capture, no settings file, the steady clock of the system. Used by a UiHost_t that is given none,
// and by the tests that do not look at the platform.
class NullHostPlatform_t final : public IHostPlatform_t
{
  public:
    void OnOverlayOpenChanged(bool) override {}
    std::string GetSettingsPath() const override { return {}; }
    std::chrono::steady_clock::time_point Now() const override { return std::chrono::steady_clock::now(); }
};

} // namespace OverlayUi
