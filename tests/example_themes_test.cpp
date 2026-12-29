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

// The themes shipped with the runtime_reload example: every sheet is accepted by the library, except Broken.json, which exists to show a refusal.

#include "ControlTestSupport.h"

#include <OverlayUi/UiHost.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

void ExampleThemesLoad()
{
    QueueFixture_t f;
    UiHost_t host(f.Queue);
    size_t count = 0;
    for (const auto &entry : std::filesystem::directory_iterator(OVERLAYUI_EXAMPLE_THEMES_DIR))
    {
        if (entry.path().extension() != ".json")
            continue;
        ++count;
        std::ifstream file(entry.path(), std::ios::binary);
        std::ostringstream text;
        text << file.rdbuf();

        const StyleSheetResult_t result = host.SetGlobalStyles(text.str());
        const bool broken               = entry.path().stem() == "Broken";
        CHECK(result.Ok() != broken);
        if (result.Ok() == broken)
            std::fprintf(stderr, "    %s: %s\n", entry.path().filename().string().c_str(), broken ? "accepted" : result.ErrorText().c_str());
    }
    CHECK(count >= 2);
}

} // namespace

int main()
{
    const TestCase_t tests[] = {TEST_CASE(ExampleThemesLoad)};
    return RunTests("example_themes_test", tests);
}
