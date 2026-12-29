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

// Private header: the only way the sources reach nlohmann-json for the documents and the descriptions (never included by a public header).

#include <OverlayUi/Document.h>

#include <string>

#include <nlohmann/json.hpp>

namespace OverlayUi::Details
{

// Keeps the order of the members, for stable descriptions.
using Json_t = nlohmann::ordered_json;

Json_t ToJson(const DocValue_t &value);

// Compact; invalid UTF-8 replaced instead of throwing.
std::string DumpJson(const Json_t &json);

} // namespace OverlayUi::Details
