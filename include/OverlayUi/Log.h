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

namespace OverlayUi
{

enum class LogLevel_e
{
    Trace,
    Debug,
    Info,
    Warn,
    Error,
};

// Receives a formatted, null terminated message. May be called from any thread.
using LogCallback_t = void (*)(LogLevel_e level, const char *message, void *userData);

// Installs the log callback. Without a callback (or with nullptr) nothing is written.
// The callback and its user data must stay valid until they are replaced or cleared.
void SetLogCallback(LogCallback_t callback, void *userData);

namespace Details
{

bool IsLogEnabled();
void Log(LogLevel_e level, const char *format, ...);

} // namespace Details

} // namespace OverlayUi

// Internal logging macros. The arguments are not evaluated when no callback is installed.
#define OVERLAYUI_LOG(level, ...)                          \
    do                                                     \
    {                                                      \
        if (::OverlayUi::Details::IsLogEnabled())          \
            ::OverlayUi::Details::Log(level, __VA_ARGS__); \
    } while (0)

#define OVERLAYUI_TRACE(...) OVERLAYUI_LOG(::OverlayUi::LogLevel_e::Trace, __VA_ARGS__)
#define OVERLAYUI_DEBUG(...) OVERLAYUI_LOG(::OverlayUi::LogLevel_e::Debug, __VA_ARGS__)
#define OVERLAYUI_INFO(...) OVERLAYUI_LOG(::OverlayUi::LogLevel_e::Info, __VA_ARGS__)
#define OVERLAYUI_WARN(...) OVERLAYUI_LOG(::OverlayUi::LogLevel_e::Warn, __VA_ARGS__)
#define OVERLAYUI_ERROR(...) OVERLAYUI_LOG(::OverlayUi::LogLevel_e::Error, __VA_ARGS__)
