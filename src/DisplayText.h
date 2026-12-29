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

#include <string>
#include <string_view>

// Private header: text that comes from data (the name of a player, the title of an item) given to an ImGui widget as a label.
//
// Dear ImGui reads a label as "<text>##<more>" or "<text>###<id>": it draws what comes before the first "##" and, with "###", uses what follows as the
// identifier. A text that contains "##" is therefore cut where the user typed it. The controls make their labels "<text>###<id>" (the identifier does
// not depend on the text: a text that changes does not lose the state of the widget) and write <text> with AppendDisplayText so that nothing of it is
// cut.
//
// The mechanism: a carriage return ("\r") goes between two consecutive '#', and after a '#' that ends the text (so that it does not join the "###" that
// follows). ImGui skips '\r' when it draws a text and when it measures it (ImFont::RenderText, ImFont::CalcTextSizeA), so the pair is drawn as "##"
// and takes the width of "##"; and "#\r#" is not "##" for the code that looks for the end of the visible text (ImGui::FindRenderedTextEnd) nor for the
// one that looks for "###" (ImHashStr). The text of the user is otherwise unchanged. (The widgets that draw their text with TextUnformatted, as Text
// and the tooltips do, show "##" as it is and need none of this.)

namespace OverlayUi::Details
{

// Appends `text` to `out` in a form that ImGui draws whole: see above.
inline void AppendDisplayText(std::string &out, std::string_view text)
{
    out.reserve(out.size() + text.size() + 8);
    for (size_t index = 0; index < text.size(); ++index)
    {
        out.push_back(text[index]);
        if (text[index] == '#' && (index + 1 == text.size() || text[index + 1] == '#'))
            out.push_back('\r');
    }
}

// `text` in a form that ImGui draws whole, to give to a widget that takes a text to show (ProgressBar overlay, ComboBox preview).
inline std::string DisplayText(std::string_view text)
{
    std::string result;
    AppendDisplayText(result, text);
    return result;
}

} // namespace OverlayUi::Details
