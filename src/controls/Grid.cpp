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
#include "CharConv.h"

#include <OverlayUi/ControlRegistry.h>
#include <OverlayUi/ViewLoader.h>

#include <charconv>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace OverlayUi::Details
{

namespace
{

enum class ColumnKind_e
{
    Fixed, // A width in pixels.
    Star,  // A share of what the fixed and automatic columns leave ("*", "2*").
    Auto,  // The width of the widest cell.
};

struct ColumnDef_t
{
    ColumnKind_e Kind = ColumnKind_e::Star;
    float Value       = 1.0f; // Pixels for Fixed, weight for Star.
};

constexpr size_t kMaxColumns = 64;

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        text.remove_suffix(1);
    return text;
}

bool ParseNumber(std::string_view text, float &value)
{
    if (text.empty())
        return false;

    const std::optional<double> parsed = Details::ParseDecimal(text);
    if (!parsed)
        return false;
    value = static_cast<float>(*parsed);
    return value > 0.0f && value < 1.0e6f;
}

// "100" (pixels), "*" or "2.5*" (weight), "Auto".
bool ParseColumn(std::string_view token, ColumnDef_t &column)
{
    token = Trim(token);
    if (token == "Auto")
    {
        column = ColumnDef_t{ColumnKind_e::Auto, 0.0f};
        return true;
    }
    if (token == "*")
    {
        column = ColumnDef_t{ColumnKind_e::Star, 1.0f};
        return true;
    }
    if (!token.empty() && token.back() == '*')
    {
        float weight = 0.0f;
        if (!ParseNumber(Trim(token.substr(0, token.size() - 1)), weight))
            return false;
        column = ColumnDef_t{ColumnKind_e::Star, weight};
        return true;
    }

    float width = 0.0f;
    if (!ParseNumber(token, width))
        return false;
    column = ColumnDef_t{ColumnKind_e::Fixed, width};
    return true;
}

// Its children laid out in a table: they fill the cells row by row, as many per row as there are columns (to leave a cell empty, put an empty
// control in it: a StackPanel without children). An invisible child keeps its cell (empty), so the columns stay aligned.
//  - Columns:       the widths, separated by commas: a number of pixels ("120"), a share of the remaining width ("*", "2*": the weight) or "Auto" (the
//                   widest cell). "120, 2*, *, Auto". At least one, at most 64; a malformed list refuses the view.
//  - Borders:       draws the borders of the cells.
//  - RowBackground: alternates the background of the rows.
//  - Children:      the cells.
// LastRect is the table. Built on the ImGui tables (BeginTable), so the same rules apply: a stretch column in a window that fits its content has
// nothing to stretch to.
class Grid_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Grid_t> &type)
    {
        type.Property("Columns", &Grid_t::_Columns).Required().Describe("Column widths, comma separated: pixels (\"120\"), a weight (\"*\", \"2*\") or \"Auto\"");
        type.Property("Borders", &Grid_t::_Borders).Describe("Draws the borders of the cells");
        type.Property("RowBackground", &Grid_t::_RowBackground).Describe("Alternates the background of the rows");
        type.Children("Children");
    }

  protected:
    void OnInitialized() override
    {
        // The table has no validation hook for a string literal: a bad list is refused here, with the pointer in the message.
        std::string_view rest = _Columns;
        for (;;)
        {
            const size_t comma           = rest.find(',');
            const std::string_view token = comma == std::string_view::npos ? rest : rest.substr(0, comma);

            ColumnDef_t column;
            if (!ParseColumn(token, column))
            {
                throw std::runtime_error(
                    Origin() + "/Columns: invalid column \"" + std::string(Trim(token)) + "\" (expected a width in pixels, \"*\", a weight such as \"2*\", or \"Auto\")");
            }
            _Defs.push_back(column);

            if (comma == std::string_view::npos)
                break;
            rest.remove_prefix(comma + 1);
        }

        if (_Defs.size() > kMaxColumns)
            throw std::runtime_error(Origin() + "/Columns: more than " + std::to_string(kMaxColumns) + " columns");
    }

    void OnDraw(const DrawContext_t &context) override
    {
        ImGuiTableFlags flags = ImGuiTableFlags_NoSavedSettings;
        if (_Borders)
            flags |= ImGuiTableFlags_Borders;
        if (_RowBackground)
            flags |= ImGuiTableFlags_RowBg;

        if (!ImGui::BeginTable("##grid", static_cast<int>(_Defs.size()), flags))
            return;

        for (const ColumnDef_t &column : _Defs)
        {
            switch (column.Kind)
            {
                case ColumnKind_e::Fixed: ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, column.Value); break;
                case ColumnKind_e::Star: ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch, column.Value); break;
                case ColumnKind_e::Auto: ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 0.0f); break;
            }
        }

        for (const auto &child : Children())
        {
            ImGui::TableNextColumn();
            child->Draw(context);
        }
        ImGui::EndTable();
    }

  private:
    std::string _Columns;
    bool _Borders       = false;
    bool _RowBackground = false;

    std::vector<ColumnDef_t> _Defs;
};

} // namespace

void RegisterGrid(ControlRegistry_t &registry)
{
    registry.Register<Grid_t>("Grid");
}

} // namespace OverlayUi::Details
