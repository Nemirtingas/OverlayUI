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

#include <OverlayUi/Log.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace OverlayUi
{

namespace
{

struct LogSink_t
{
    LogCallback_t Callback = nullptr;
    void *UserData         = nullptr;
};

std::recursive_mutex _SinkMutex;
LogSink_t _Sink;
std::atomic<bool> _Enabled{false};

} // namespace

void SetLogCallback(LogCallback_t callback, void *userData)
{
    std::lock_guard<std::recursive_mutex> lock(_SinkMutex);
    _Sink.Callback = callback;
    _Sink.UserData = callback == nullptr ? nullptr : userData;
    _Enabled.store(callback != nullptr, std::memory_order_release);
}

namespace Details
{

bool IsLogEnabled()
{
    return _Enabled.load(std::memory_order_acquire);
}

void Log(LogLevel_e level, const char *format, ...)
{
    std::vector<char> buffer(512);

    va_list args;
    va_start(args, format);
    va_list argsCopy;
    va_copy(argsCopy, args);
    int size = std::vsnprintf(buffer.data(), buffer.size(), format, args);
    va_end(args);

    if (size >= 0 && static_cast<size_t>(size) >= buffer.size())
    {
        buffer.resize(static_cast<size_t>(size) + 1);
        std::vsnprintf(buffer.data(), buffer.size(), format, argsCopy);
    }
    va_end(argsCopy);

    if (size < 0)
        return;

    // The callback runs under the lock so that it cannot be cleared while it is executing; the mutex is recursive so that it may log or reset itself.
    std::lock_guard<std::recursive_mutex> lock(_SinkMutex);
    if (_Sink.Callback != nullptr)
        _Sink.Callback(level, buffer.data(), _Sink.UserData);
}

} // namespace Details

} // namespace OverlayUi
