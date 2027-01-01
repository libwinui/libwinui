// SPDX-License-Identifier: MIT
#include "winui/ui/collections/TableView.hpp"

#include "../menus/ContextMenuPopup.hpp"
#include "../themes/ControlChrome.hpp"
#include "winui/core/Color.hpp"
#include "winui/core/DirtyFlags.hpp"
#include "winui/core/Geometry.hpp"
#include "winui/core/Index.hpp"
#include "winui/core/Input.hpp"
#include "winui/core/Strings.hpp"
#include "winui/render/Bevel.hpp"
#include "winui/render/Chrome.hpp"
#include "winui/render/FocusRing.hpp"
#include "winui/render/IconGlyph.hpp"
#include "winui/render/PathGeometry.hpp"
#include "winui/render/Renderer.hpp"
#include "winui/render/Text.hpp"
#include "winui/render/TextAnalyzer.hpp"
#include "winui/ui/Animation.hpp"
#include "winui/ui/Element.hpp"
#include "winui/ui/Window.hpp"
#include "winui/ui/collections/VirtualListControl.hpp"
#include "winui/ui/panels/Grid.hpp"
#include "winui/ui/text/TextBox.hpp"
#include "winui/ui/themes/Theme.hpp"

#ifndef LIBWINUI_MODULE
#include <algorithm>
#include <charconv>
#include <format>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <cmath>
#include <compare>
#include <cstddef>
#endif

namespace ui
{

namespace
{
constexpr float TableViewHoverOverlayAlpha = 0.10f;
// The banded row of a theme without the tabular palette: a faint wash of its own text color.
constexpr float EraBandingAlpha = 0.06f;

// The cell and header text inset of the Fluent look: 12 DIP at each side, and what the row
// height leaves round one line of text, with the text 1 DIP above center. The era packs keep
// their own theme.padding.
constexpr float CellPaddingSide = 12.0f;
constexpr float TextLineHeight  = 20.0f;

// The ring round a selected row, and the era packs' border round a disabled selection.
constexpr float SelectionStroke            = 1.0f;
constexpr float EraSelectedBorderThickness = 2.0f;
// Where a row's fills and rings sit inside it: off its sides and top, and above its bottom
// separator.
constexpr Thickness RowChromeInset = Edges{.left = 3.0f, .top = 2.0f, .right = 3.0f, .bottom = 3.0f};
// How long a selected row's ring, and the arrow an unsorted header offers, take to fade in.
constexpr Duration SelectionFadeTime{83.0};
// A header drag that moves a column starts this far from the press. The headers it passes slide
// aside by its width over 200 ms, fast at first.
constexpr float       ColumnDragThreshold = 4.0f;
constexpr Duration    HeaderSlideTime{200.0};
constexpr CubicBezier HeaderSlideCurve{0.1f, 0.9f, 0.2f, 1.0f};
// The table's own border, in the grid line color, round the header and the rows.
constexpr float BorderThickness = 1.0f;
// The strip at a header's trailing edge that drags its width.
constexpr float ResizeGripperWidth = 8.0f;
// The sort indicator's box, and the gap between it and the caption. The Fluent look keeps the
// room on every sortable header, inside its padding. The era packs draw a chevron glyph in the
// box on the sorted header's trailing edge.
constexpr float SortIndicatorSize      = 16.0f;
constexpr float SortIndicatorGap       = 4.0f;
constexpr float SortIndicatorGlyphSize = 12.0f;
// ChevronUpSmall / ChevronDownSmall.
constexpr IconGlyph SortAscendingGlyph{0xE96D};
constexpr IconGlyph SortDescendingGlyph{0xE96E};
// An arrow up beside three lines growing in length, in a 16 DIP box. Descending flips it.
constexpr std::string_view SortArrowPath =
    "M13 14.5C13 14.7761 12.7761 15 12.5 15C12.2239 15 12 14.7761 12 14.5V2.70711L10.8536 3.85355C10.6583 "
    "4.04882 10.3417 4.04882 10.1464 3.85355C9.95118 3.65829 9.95118 3.34171 10.1464 3.14645L12.1464 "
    "1.14645C12.3417 0.951185 12.6583 0.951185 12.8536 1.14645L14.8536 3.14645C15.0488 3.34171 15.0488 "
    "3.65829 14.8536 3.85355C14.6583 4.04882 14.3417 4.04882 14.1464 3.85355L13 2.70711V14.5ZM2.5 13C2.22386 "
    "13 2 12.7761 2 12.5C2 12.2239 2.22386 12 2.5 12H9.5C9.77614 12 10 12.2239 10 12.5C10 12.7761 9.77614 "
    "13 9.5 13H2.5ZM4.5 10C4.22386 10 4 9.77614 4 9.5C4 9.22386 4.22386 9 4.5 9H9.5C9.77614 9 10 9.22386 10 "
    "9.5C10 9.77614 9.77614 10 9.5 10H4.5ZM6 6.5C6 6.77614 6.22386 7 6.5 7H9.5C9.77614 7 10 6.77614 10 "
    "6.5C10 6.22386 9.77614 6 9.5 6H6.5C6.22386 6 6 6.22386 6 6.5Z";

// Draws the sort arrow in the 16 DIP `box`, pointing up for ascending.
void draw_sort_arrow(Renderer& renderer, const Rect& box, bool descending, Color color)
{
    static const PathGeometry arrow = PathGeometry::parse(SortArrowPath).value_or(PathGeometry{});
    const Matrix flip = descending ? Matrix::scale(1.0f, -1.0f) * Matrix::translation(0.0f, SortIndicatorSize) : Matrix{};
    renderer.draw_geometry(DrawGeometry{
        .geometry = arrow.transformed(flip * Matrix::translation(box.left(), box.top())),
        .fill     = Brush{color},
    });
}
// How far Left/Right scroll the columns sideways.
constexpr float HorizontalKeyStep = 40.0f;
// How far Alt+Left/Right on a column header narrows or widens the column, and how many times as
// far with Shift.
constexpr float HeaderKeyResizeStep       = 8.0f;
constexpr float HeaderKeyResizeShiftSteps = 4.0f;

constexpr float GroupChevronGlyphSize = 12.0f;
// A tree row's chevron gutter before its first cell, and how much further each level is indented.
constexpr float TreeExpanderSize = 24.0f;
constexpr float TreeIndentStep   = 16.0f;
// ChevronDown while expanded, ChevronRight while collapsed.
constexpr IconGlyph GroupExpandedGlyph{0xE70D};
constexpr IconGlyph GroupCollapsedGlyph{0xE76C};
// Where a group header's hover and press fill sits: off its top, and above its bottom line.
constexpr Thickness GroupHeaderChromeInset = Edges{.top = 2.0f, .bottom = 3.0f};

// `CharacterEllipsis`: the longest start of `text` that still fits `width` with an ellipsis after
// it, cut between clusters. Text that fits comes back unchanged. Headers and cells both trim, so
// a header too wide for its column degrades the same way as the cells under it.
[[nodiscard]] std::string trim_to_width(const std::string& text, const TextStyle& style, float width, const TextMeasurer& measurer)
{
    const auto fits = [&](std::string_view s) { return measurer.measure(s, style).width <= width + 0.5f; };
    if (text.empty() || fits(text))
    {
        return text;
    }
    std::vector<std::size_t> stops{0};
    for (std::size_t i = 0; i < text.size();)
    {
        i = text_analyzer().next_cluster(text, i);
        stops.push_back(i);
    }
    std::size_t lo = 0;
    std::size_t hi = stops.size() - 1;
    while (lo < hi)
    {
        const std::size_t mid = (lo + hi + 1) / 2;
        if (fits(text.substr(0, stops[mid]) + "…"))
        {
            lo = mid;
        }
        else
        {
            hi = mid - 1;
        }
    }
    std::size_t cut = stops[lo];
    while (cut > 0 && text[cut - 1] == ' ')
    {
        --cut;
    }
    return text.substr(0, cut) + "…";
}

// `wrapped`: a content-sized row's cells wrap instead of being trimmed.
[[nodiscard]] TextStyle cell_text_style(const Theme& theme, bool wrapped = false)
{
    TextStyle style  = theme.text_style;
    style.horizontal = TextAlign::Leading;
    if (wrapped)
    {
        style.wrapping = TextWrapping::Wrap;
    }
    return style;
}

[[nodiscard]] TextStyle header_text_style(const Theme& theme)
{
    return cell_text_style(theme);
}


// High contrast over the Fluent eras, which has its own table look. The era packs' contrast
// schemes keep their era's.
[[nodiscard]] bool fluent_contrast(const Theme& theme)
{
    return theme.high_contrast && (theme.variant == ThemeVariant::Fluent2 || theme.variant == ThemeVariant::Fluent);
}

// The Fluent eras' table metrics, high contrast included.
[[nodiscard]] bool fluent_metrics(const Theme& theme)
{
    return detail::controls(theme).list_item_subtle_selection || fluent_contrast(theme);
}

// The group header row: its side padding, the gutter holding the chevron, the gaps after the
// gutter and after the key, and the key's weight.
struct GroupHeaderMetrics
{
    float      left;
    float      right;
    float      gutter;
    float      key_gap;
    float      count_gap;
    FontWeight weight;
};

[[nodiscard]] GroupHeaderMetrics group_metrics(const Theme& theme)
{
    if (fluent_metrics(theme))
    {
        return {.left = 4.0f, .right = 12.0f, .gutter = 12.0f, .key_gap = 4.0f, .count_gap = 8.0f, .weight = FontWeight::Regular};
    }
    return {.left = 8.0f, .right = 16.0f, .gutter = 24.0f, .key_gap = 6.0f, .count_gap = 6.0f, .weight = FontWeight::SemiBold};
}

[[nodiscard]] TextStyle group_key_style(const Theme& theme)
{
    TextStyle style = cell_text_style(theme);
    style.weight    = group_metrics(theme).weight;
    return style;
}

// The count's opacity over the key's color: the secondary text over the primary one.
[[nodiscard]] float group_count_opacity(const Theme& theme)
{
    if (fluent_contrast(theme))
    {
        return 1.0f;
    }
    return theme.dark ? 0.77f : 0.7f;
}

// Where a text cell or a header caption sits in a cell `row_height` tall.
[[nodiscard]] Thickness cell_padding(const Theme& theme, float row_height)
{
    if (!fluent_metrics(theme))
    {
        return theme.padding;
    }
    const float around = std::max(0.0f, (row_height - TextLineHeight) * 0.5f);
    return Edges{.left   = CellPaddingSide,
                 .top    = std::max(0.0f, around - 1.0f),
                 .right  = CellPaddingSide,
                 .bottom = around + 1.0f};
}

// The text rect of a cell, a single line centered in what the padding leaves. The era packs
// center in the whole height unless the text wraps.
[[nodiscard]] Rect text_rect(const Rect& cell, const Thickness& padding, const Theme& theme, bool wrapped)
{
    const bool inset_vertically = wrapped || fluent_metrics(theme);
    return Rect{cell.left() + padding.left,
                cell.top() + (inset_vertically ? padding.top : 0.0f),
                std::max(0.0f, cell.width - padding.horizontal()),
                std::max(0.0f, cell.height - (inset_vertically ? padding.vertical() : 0.0f))};
}

// Where a template cell goes: the cell less the side padding under the Fluent look, and less a
// tree row's indent and chevron (`tree`, included in `padding`) in every theme.
[[nodiscard]] Rect template_rect(const Rect& cell, const Thickness& padding, float tree, const Theme& theme)
{
    if (!fluent_metrics(theme))
    {
        return Rect{cell.left() + tree, cell.top(), std::max(0.0f, cell.width - tree), cell.height};
    }
    return Rect{cell.left() + padding.left, cell.top(), std::max(0.0f, cell.width - padding.horizontal()), cell.height};
}

// The grid lines, the header's bottom line and the outer border. GrayText under high contrast.
[[nodiscard]] Color grid_line_color(const Theme& theme)
{
    if (detail::controls(theme).list_item_subtle_selection)
    {
        return theme.palette.tabular_grid_line;
    }
    return fluent_contrast(theme) ? theme.colors().text_disabled : theme.surfaces.separator_dark;
}

// Fills `cell` with its top-left and top-right corners rounded by `radius` where `left` and
// `right` say, the rest square: a rounded rect pushed past the square sides, clipped to the cell.
void fill_top_corners(Renderer& renderer, const Rect& cell, float radius, bool left, bool right, Color color)
{
    if (radius <= 0.0f || (!left && !right))
    {
        renderer.fill_rounded_rect(cell, 0.0f, color);
        return;
    }
    const float from = left ? cell.left() : cell.left() - radius;
    const float to   = right ? cell.right() : cell.right() + radius;
    renderer.push_clip(cell);
    renderer.fill_rounded_rect(Rect{from, cell.top(), to - from, cell.height + radius}, radius, color);
    renderer.pop_clip();
}

[[nodiscard]] float clamp_width(float width, const TableViewColumn& column)
{
    const float lo = std::max(0.0f, column.min_width);
    return std::clamp(width, lo, std::max(lo, column.max_width));
}

// A whole string read as a number, or nullopt.
[[nodiscard]] std::optional<double> as_number(const std::string& text)
{
    if (text.empty())
    {
        return std::nullopt;
    }
    double      value    = 0.0;
    const char* end      = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(text.data(), end, value);
    if (ec != std::errc{} || ptr != end || std::isnan(value))
    {
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] char fold(char c)
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

// A group header's item count, in parentheses.
[[nodiscard]] std::string group_count_text(std::size_t count)
{
    return std::format("({})", count);
}

const std::string EmptyText;
// No resize hold on a star column.
constexpr float NoHold = std::numeric_limits<float>::quiet_NaN();
} // namespace

// ---- automation nodes ----
// A text cell is drawn by its row and has no Element, and a template cell's Element belongs to the
// table, so each cell of a row in view gets one of these when a client first asks for it. Its row
// owns it.
class TableViewCellAutomation final : public Element, private GridItemProvider, private TableItemProvider
{
public:
    TableViewCellAutomation(TableViewControl* owner, Element* row, std::size_t position, std::size_t column) :
        owner_(owner),
        position_(position),
        column_(column)
    {
        set_parent_of(*this, row);
    }

    void place(const Rect& rect)
    {
        detail::LayoutAccess::set_bounds(*this, rect);
    }

    [[nodiscard]] AutomationRole automation_role() const override
    {
        return content() != nullptr ? AutomationRole::Custom : AutomationRole::Text;
    }
    void automation_children(std::vector<Element*>& out) const override
    {
        if (Element* shown = content())
        {
            out.push_back(shown);
        }
    }

protected:
    [[nodiscard]] std::string automation_name_fallback() const override
    {
        return owner_->cell_text(owner_->row_at(position_), column_);
    }

    [[nodiscard]] Size measure_override(Size, const MeasureContext&) const override
    {
        return {};
    }
    void render_override(Renderer&, const RenderContext&) const override
    {
    }


private:
    // The open editor or the template Element this cell shows, if any.
    [[nodiscard]] Element* content() const
    {
        const std::size_t row = owner_->row_at(position_);
        if (owner_->editor_ != nullptr && owner_->edit_row_ == row && owner_->edit_column_ == column_)
        {
            return owner_->editor_.get();
        }
        if (const TableViewControl::RealizedRow* realized = owner_->realized(row);
            realized != nullptr && column_ < realized->cells.size())
        {
            return realized->cells[column_].get();
        }
        return nullptr;
    }

    TableViewControl* owner_;
    std::size_t       position_;
    std::size_t       column_;

private:
    // ---- automation providers ----
    void automation_providers(AutomationProviders& out) override
    {
        out.grid_item  = this;
        out.table_item = this;
    }
    [[nodiscard]] std::size_t grid_item_row() const override
    {
        return position_;
    }
    [[nodiscard]] std::size_t grid_item_column() const override
    {
        return owner_->shown_column_number(column_);
    }
    [[nodiscard]] Element* grid_item_container() const override
    {
        return owner_;
    }
    void table_item_column_headers(std::vector<Element*>& out) const override
    {
        if (Element* header = owner_->header_item_automation(column_))
        {
            out.push_back(header);
        }
    }
};

// One column header, under the header strip's node. Invoke sorts by it, as a click does.
class TableViewHeaderItemAutomation final : public Element, private InvokeProvider
{
public:
    TableViewHeaderItemAutomation(TableViewControl* owner, Element* header, std::size_t column) :
        owner_(owner),
        column_(column)
    {
        set_parent_of(*this, header);
    }

    void place(const Rect& rect)
    {
        detail::LayoutAccess::set_bounds(*this, rect);
    }

    [[nodiscard]] AutomationRole automation_role() const override
    {
        return AutomationRole::HeaderItem;
    }
    void automation_children(std::vector<Element*>& out) const override
    {
        (void)out;
    }

protected:
    void automation_providers(AutomationProviders& out) override
    {
        if (sortable())
        {
            out.invoke = this;
        }
    }
    [[nodiscard]] std::string automation_name_fallback() const override
    {
        return column_ < owner_->columns_.size() ? owner_->columns_[column_].header : std::string{};
    }
    // How to move the column, on a header the user can move.
    [[nodiscard]] std::string automation_help_text_fallback() const override
    {
        return owner_->reorder_slots(column_, false).movable() ? strings().table_view.move_column_help : std::string{};
    }

    [[nodiscard]] Size measure_override(Size, const MeasureContext&) const override
    {
        return {};
    }
    void render_override(Renderer&, const RenderContext&) const override
    {
    }


private:
    [[nodiscard]] bool sortable() const
    {
        return owner_->can_user_sort_columns_ && column_ < owner_->columns_.size() && owner_->columns_[column_].can_sort;
    }

    TableViewControl* owner_;
    std::size_t       column_;

private:
    bool invoke() override
    {
        if (!sortable() || !owner_->is_enabled())
        {
            return false;
        }
        (void)owner_->toggle_sort_direction(column_);
        return true;
    }
};

// The header strip: a Header node over one HeaderItem per column.
class TableViewHeaderAutomation final : public Element
{
public:
    explicit TableViewHeaderAutomation(TableViewControl* owner) : owner_(owner)
    {
        set_parent_of(*this, owner);
    }

    // Matches the items to the columns and places everything over the strip.
    void sync()
    {
        const std::size_t count = owner_->columns_.size();
        while (items_.size() > count)
        {
            items_.pop_back();
        }
        while (items_.size() < count)
        {
            items_.push_back(std::make_unique<TableViewHeaderItemAutomation>(owner_, this, items_.size()));
        }
        const Rect strip = owner_->bounds();
        detail::LayoutAccess::set_bounds(*this, Rect{strip.left(), strip.top(), strip.width, owner_->header_height_});
        for (std::size_t c = 0; c < count; ++c)
        {
            items_[c]->place(
                Rect{strip.left() + owner_->column_left(c), strip.top(), owner_->column_actual_width(c), owner_->header_height_});
        }
    }

    [[nodiscard]] Element* item(std::size_t column) const
    {
        return column < items_.size() ? items_[column].get() : nullptr;
    }

    [[nodiscard]] AutomationRole automation_role() const override
    {
        return AutomationRole::Header;
    }
    void automation_children(std::vector<Element*>& out) const override
    {
        for (const std::size_t c : owner_->column_order_)
        {
            if (c < items_.size() && owner_->columns_[c].visible)
            {
                out.push_back(items_[c].get());
            }
        }
    }

protected:
    [[nodiscard]] Size measure_override(Size, const MeasureContext&) const override
    {
        return {};
    }
    void render_override(Renderer&, const RenderContext&) const override
    {
    }


private:
    TableViewControl*                                           owner_;
    std::vector<std::unique_ptr<TableViewHeaderItemAutomation>> items_;
};

// Reads selection, column geometry and cell text live from `owner_` on every render() instead of
// baking them in, as a list row does. `position_` is the row's place in the sorted, grouped view; a
// position the owner reports as a group header draws that header instead of cells.
//
// A template cell or an open editor is owned by the table, not by this row: VirtualList builds its
// rows again on every arrange and scroll step, and a check box or a TextBox must keep its state
// (and focus) across that. The row only measures, arranges, draws and routes input to them.
class TableViewRow final : public Element, private SelectionItemProvider, private ExpandCollapseProvider
{
public:
    TableViewRow(TableViewControl* owner, std::size_t position) : owner_(owner), position_(position)
    {
    }

    // ---- automation ----
    [[nodiscard]] std::size_t position() const
    {
        return position_;
    }
    [[nodiscard]] AutomationRole automation_role() const override
    {
        return header() ? AutomationRole::Group : AutomationRole::DataItem;
    }
    // A group header expands and collapses its group, a data row is selected, and a tree row with
    // rows under it expands and collapses too.
    void automation_providers(AutomationProviders& out) override
    {
        if (header())
        {
            out.expand_collapse = this;
        }
        else
        {
            out.selection_item = this;
            if (owner_->row_has_children(row()))
            {
                out.expand_collapse = this;
            }
        }
    }
    [[nodiscard]] bool item_selected() const override
    {
        return !header() && owner_->is_row_selected(row());
    }
    bool select_item() override
    {
        if (header() || !owner_->is_enabled() || owner_->selection_mode() == SelectionMode::None)
        {
            return false;
        }
        owner_->set_selected_row(row());
        return true;
    }
    bool add_to_selection() override
    {
        const SelectionMode mode = owner_->selection_mode();
        if (mode == SelectionMode::Single)
        {
            return select_item();
        }
        if (header() || !owner_->is_enabled() || mode == SelectionMode::None)
        {
            return false;
        }
        std::vector<std::size_t> rows = owner_->selected_rows();
        rows.push_back(row());
        owner_->set_selected_rows(std::move(rows));
        return true;
    }
    bool remove_from_selection() override
    {
        if (header() || !owner_->is_enabled() || owner_->selection_mode() == SelectionMode::None)
        {
            return false;
        }
        std::vector<std::size_t> rows = owner_->selected_rows();
        std::erase(rows, row());
        owner_->set_selected_rows(std::move(rows));
        return true;
    }
    [[nodiscard]] bool expanded_state() const override
    {
        return header() ? owner_->is_group_expanded(owner_->position_group(position_)) : owner_->is_row_expanded(row());
    }
    bool set_expanded_state(bool expanded) override
    {
        if (!owner_->is_enabled())
        {
            return false;
        }
        if (header())
        {
            owner_->set_group_expanded(owner_->position_group(position_), expanded); // may rebuild this row
            return true;
        }
        if (!owner_->row_has_children(row()))
        {
            return false;
        }
        owner_->set_row_expanded(row(), expanded); // may rebuild this row
        return true;
    }
    void automation_children(std::vector<Element*>& out) const override
    {
        if (header())
        {
            if (Element* content = owner_->group_header_element(owner_->position_group(position_)))
            {
                out.push_back(content);
            }
            return;
        }
        for (const std::size_t c : owner_->column_order_)
        {
            if (owner_->columns_[c].visible)
            {
                out.push_back(cell_automation(c));
            }
        }
    }
    // Takes the cells' nodes of the row this one replaces, so a client keeps the cell it reads
    // across a layout or a scroll step.
    void take_cell_automation(TableViewRow& before)
    {
        if (header() || before.cell_automation_.size() != owner_->columns_.size() || before.cell_row_ != row())
        {
            return;
        }
        cell_row_        = before.cell_row_;
        cell_automation_ = std::move(before.cell_automation_);
        for (std::size_t c = 0; c < cell_automation_.size(); ++c)
        {
            set_parent_of(*cell_automation_[c], this);
            cell_automation_[c]->place(cell_automation_rect(c));
        }
    }
    void drop_cell_automation()
    {
        for (std::unique_ptr<TableViewCellAutomation>& cell : cell_automation_)
        {
            detail::retire(std::move(cell));
        }
        cell_automation_.clear();
    }
    [[nodiscard]] Rect cell_automation_rect(std::size_t column) const
    {
        return Rect{bounds().left() + owner_->column_left(column),
                    bounds().top(),
                    owner_->column_actual_width(column),
                    bounds().height};
    }
    // The node of cell `column`, built with the rest of the row's on first use.
    [[nodiscard]] TableViewCellAutomation* cell_automation(std::size_t column) const
    {
        const std::size_t count = owner_->columns_.size();
        if (cell_automation_.size() != count)
        {
            cell_automation_.clear();
            cell_row_  = row();
            auto* self = const_cast<TableViewRow*>(this); // NOLINT(cppcoreguidelines-pro-type-const-cast): a cache
            for (std::size_t c = 0; c < count; ++c)
            {
                cell_automation_.push_back(std::make_unique<TableViewCellAutomation>(owner_, self, position_, c));
                cell_automation_.back()->place(cell_automation_rect(c));
            }
        }
        return column < cell_automation_.size() ? cell_automation_[column].get() : nullptr;
    }

protected:
    [[nodiscard]] std::string automation_name_fallback() const override
    {
        if (header())
        {
            return owner_->group_key(owner_->position_group(position_));
        }
        // The shown cells, left to right.
        const std::vector<std::string>& cells = cells_of(row());
        std::string                     joined;
        for (const std::size_t c : owner_->column_order_)
        {
            if (c >= cells.size() || !owner_->columns_[c].visible)
            {
                continue;
            }
            if (!joined.empty())
            {
                joined += ", ";
            }
            joined += cells[c];
        }
        return joined;
    }

    void render_override(Renderer& renderer, const RenderContext& context) const override
    {
        const Theme& theme = context.theme;
        if (header())
        {
            render_group_header(renderer, theme);
            return;
        }
        const std::size_t row      = this->row();
        const bool        selected = owner_->is_row_selected(row);
        const bool        enabled  = owner_->is_enabled();
        // A disabled grid takes no pointer input, but a row may still remember the hover it had.
        const ButtonState state = !enabled   ? ButtonState::Disabled
                                  : pressed_ ? ButtonState::Pressed
                                  : hovered_ ? ButtonState::Hover
                                             : ButtonState::Normal;

        const bool subtle   = detail::controls(theme).list_item_subtle_selection;
        const bool contrast = fluent_contrast(theme);
        // The alternating row background. High contrast bands only in a color the app gives.
        std::optional<Color> band;
        if (owner_->alternating_rows_ && position_ % 2 == 1)
        {
            band = owner_->alternating_background_.resolve(theme);
            if (!band && subtle)
            {
                band = theme.palette.tabular_row_alternating;
            }
            else if (!band && !contrast)
            {
                band = theme.colors().text.with_alpha(EraBandingAlpha);
            }
        }

        if (subtle && !detail::controls(theme).row_selection_fills)
        {
            // Every fill sits inset in the row above its bottom separator, and a state fill takes
            // the band's place. The selected row is ringed in accent, its fill inside the ring.
            const Rect  chrome     = chrome_rect();
            const float radius     = theme.corner_radius;
            const Color state_fill = !enabled ? (selected ? theme.palette.subtle_fill_secondary : colors::Transparent)
                                              : detail::subtle_row_background(theme, state, selected);
            const Color fill       = state_fill.a > 0.0f ? state_fill : band.value_or(colors::Transparent);
            if (fill.a > 0.0f)
            {
                renderer.fill_rounded_rect(selected ? chrome.inset(Thickness{SelectionStroke}) : chrome,
                                           selected ? std::max(0.0f, radius - SelectionStroke) : radius,
                                           fill);
            }
            if (selected)
            {
                const Color ring = enabled ? theme.colors().accent : theme.palette.accent_fill_disabled;
                stroke_rounded_rect_inside(renderer,
                                           chrome,
                                           radius,
                                           ring.with_alpha(ring.a * owner_->selection_opacity(row)),
                                           SelectionStroke);
            }
        }
        else if (subtle)
        {
            // Accent-filled selection: the band under every state fill.
            if (band)
            {
                renderer.fill_rounded_rect(bounds(), 0.0f, *band);
            }
            // A disabled row has no background, selected or not.
            const Color bg = enabled ? detail::subtle_row_background(theme, state, selected) : colors::Transparent;
            if (bg.a > 0.0f)
            {
                renderer.fill_rounded_rect(bounds(), theme.corner_radius, bg);
            }
        }
        else if (contrast)
        {
            // High contrast keeps the row's colors and shows each state as a ring: Highlight, or
            // ButtonText on a selected row under the pointer. A disabled selection is GrayText.
            if (band)
            {
                renderer.fill_rounded_rect(chrome_rect(), theme.corner_radius, *band);
            }
            const bool  hot  = enabled && (hovered_ || pressed_);
            const Color ring = !enabled          ? theme.colors().text_disabled
                               : selected && hot ? theme.button_normal.text
                                                 : theme.colors().selection;
            if (selected || hot)
            {
                const float opacity = selected && !hot ? owner_->selection_opacity(row) : 1.0f;
                stroke_rounded_rect_inside(renderer,
                                           chrome_rect(),
                                           theme.corner_radius,
                                           ring.with_alpha(ring.a * opacity),
                                           SelectionStroke);
            }
        }
        else
        {
            if (band)
            {
                renderer.fill_rounded_rect(bounds(), 0.0f, *band);
            }
            if (!enabled)
            {
                // A selected row in a disabled grid: the selection kept as a disabled-color
                // border rather than a fill.
                if (selected)
                {
                    stroke_rounded_rect_inside(renderer, bounds(), 0.0f, theme.colors().text_disabled, EraSelectedBorderThickness);
                }
            }
            else if (selected)
            {
                renderer.fill_rounded_rect(bounds(), 0.0f, theme.colors().selection);
            }
            else if (hovered_)
            {
                renderer.fill_rounded_rect(bounds(),
                                           0.0f,
                                           theme.colors().control_fill_hover.with_alpha(TableViewHoverOverlayAlpha));
            }
        }

        // The row's text: the primary text color where the row is never filled, HighlightText on
        // a Highlight-filled selection, and the disabled text color on a disabled grid.
        const bool  filled     = enabled && selected && !subtle && !contrast; // with the selection color
        const Color text_color = !enabled ? theme.colors().text_disabled
                                 : filled ? theme.colors().selection_text
                                          : theme.colors().text;
        const auto& cells      = cells_of(row);

        const Thickness base_padding = cell_padding(theme, owner_->row_height_);
        const bool      wrapped      = owner_->size_rows_to_content_;
        const TextStyle style        = cell_text_style(theme, wrapped);
        const bool      vertical     = owner_->wants_vertical_lines();
        const Color     line_color   = grid_line_color(theme);
        // The trimmed text from measure() while it is still this row's; the raw cell otherwise.
        const bool                           trimmed  = display_row_ == row;
        const TableViewControl::RealizedRow* realized = owner_->realized(row);
        const bool                           editing  = this->editing();

        std::optional<Theme> row_theme; // for the template cells of a filled row
        // The one place a cell is drawn: its editor, its template Element or its text, then its
        // trailing grid line.
        const auto draw_cell = [&](std::size_t c)
        {
            if (!owner_->columns_[c].visible)
            {
                return;
            }
            const Thickness padding = owner_->lead_padding(c, base_padding, theme, row);
            const float     left    = bounds().left() + owner_->column_left(c);
            const float     width   = owner_->column_actual_width(c);
            const Rect      cell{left, bounds().top(), width, bounds().height};
            if (c == owner_->lead_column() && owner_->row_has_children(row))
            {
                // The tree row's chevron, in the gutter before its first cell.
                const bool expanded = owner_->is_row_expanded(row);
                renderer.push_clip(cell);
                draw_disclosure(renderer,
                                theme,
                                expanded ? GroupExpandedGlyph : GroupCollapsedGlyph,
                                expanded ? ArrowDirection::Down : ArrowDirection::Right,
                                owner_->tree_gutter(row, bounds(), theme),
                                text_color,
                                GroupChevronGlyphSize);
                renderer.pop_clip();
            }
            const Element* content = editing && c == owner_->edit_column_                ? owner_->editor_.get()
                                     : realized != nullptr && c < realized->cells.size() ? realized->cells[c].get()
                                                                                         : nullptr;
            if (content != nullptr)
            {
                renderer.push_clip(cell);
                if (filled && !(editing && content == owner_->edit_box_)) // the TextBox fills its own field
                {
                    if (!row_theme)
                    {
                        row_theme = detail::selected_row_theme(theme, text_color);
                    }
                    content->render(renderer, context.with_theme(*row_theme));
                }
                else
                {
                    content->render(renderer, context);
                }
                renderer.pop_clip();
            }
            else
            {
                const std::string& text = trimmed && c < display_.size() ? display_[c]
                                                                         : (c < cells.size() ? cells[c] : EmptyText);
                renderer.draw_text(text, text_rect(cell, padding, theme, wrapped), text_color, style);
            }
            if (vertical && !owner_->trailing_line_suppressed(c))
            {
                // The vertical grid line: the cell's trailing edge.
                renderer.stroke_line(Point{left + width, bounds().top()},
                                     Point{left + width, bounds().bottom()},
                                     line_color,
                                     1.0f);
            }
        };

        owner_->for_each_column_in_paint_order(renderer, bounds().top(), bounds().height, draw_cell);

        if (owner_->wants_horizontal_lines() && !bottom_line_suppressed())
        {
            // The grid line color and thickness: the row separator, bottom edge only.
            renderer.stroke_line(Point{bounds().left(), bounds().bottom()},
                                 Point{bounds().right(), bounds().bottom()},
                                 line_color,
                                 1.0f);
        }
    }

    bool pointer_override(const PointerEvent& e) override
    {
        bool handled = false;
        switch (e.action)
        {
            case PointerAction::Move:
                if (const bool inside = bounds().contains(e.position); inside != hovered_)
                {
                    hovered_ = inside;
                    mark_dirty(DirtyFlags::Visual);
                }
                break;
            case PointerAction::Down:
                if (e.button == PointerButton::Left && !header() && owner_->row_has_children(row()) &&
                    on_chevron(e.position))
                {
                    // The chevron toggles on the release and leaves the selection alone.
                    gutter_pressed_ = true;
                    handled         = true;
                    break;
                }
                if (e.button == PointerButton::Left && bounds().contains(e.position))
                {
                    pressed_ = true;
                    hovered_ = true;
                    handled  = true;
                    mark_dirty(DirtyFlags::Visual);
                    shift_ = e.modifiers.shift;
                    ctrl_  = e.modifiers.ctrl;
                    if (!header())
                    {
                        owner_->cell_pressed(position_, e.position.x, e.click_count);
                    }
                }
                break;
            case PointerAction::Up:
                if (e.button == PointerButton::Left && std::exchange(gutter_pressed_, false))
                {
                    if (on_chevron(e.position))
                    {
                        owner_->toggle_row(row()); // the last thing this row does: it may be rebuilt
                    }
                    return true;
                }
                if (e.button == PointerButton::Left)
                {
                    const bool clicked = pressed_ && bounds().contains(e.position);
                    handled            = pressed_;
                    if (pressed_)
                    {
                        pressed_ = false;
                        mark_dirty(DirtyFlags::Visual);
                    }
                    if (clicked)
                    {
                        // The click is the last thing this row does: either call can rebuild the
                        // rows, this one included.
                        if (header())
                        {
                            owner_->group_header_clicked(position_);
                        }
                        else
                        {
                            owner_->row_clicked(position_, shift_, ctrl_);
                        }
                        return true;
                    }
                }
                break;
            case PointerAction::Leave:
                gutter_pressed_ = false;
                if (hovered_ || pressed_)
                {
                    hovered_ = false;
                    pressed_ = false;
                    mark_dirty(DirtyFlags::Visual);
                }
                break;
            default:
                break;
        }
        return handled;
    }

    // The row's template cells and its editor are the table's children, drawn over the row.
    void hit_test_children(Point /*p*/, std::vector<Element*>& out) const override
    {
        if (header())
        {
            return;
        }
        if (editing())
        {
            out.push_back(owner_->editor_.get());
        }
        if (const TableViewControl::RealizedRow* realized = owner_->realized(row()))
        {
            for (auto it = realized->cells.rbegin(); it != realized->cells.rend(); ++it)
            {
                if (*it)
                {
                    out.push_back(it->get());
                }
            }
        }
    }

    // A realized row is always measured before it is arranged (VirtualList::reflow()), so this is
    // where the trimmed cell text is worked out; render() has no measurer.
    [[nodiscard]] Size measure_override(Size available, const MeasureContext& context) const override
    {
        // An unbounded height asks how tall the content is (the table sizes its rows to it).
        const bool to_content = !std::isfinite(available.height);
        Size       size{std::isfinite(available.width) ? available.width : 0.0f,
                        to_content ? owner_->row_height_ : available.height};
        if (header())
        {
            measure_group_header(size.width, context);
            if (Element* content = owner_->realize_group_header(owner_->position_group(position_)))
            {
                (void)content->measure(Size{header_content_width(size.width, context.theme), size.height}, context);
            }
            return size;
        }
        const auto&     columns      = owner_->columns_;
        const auto&     cells        = cells_of(row());
        const Thickness base_padding = cell_padding(context.theme, owner_->row_height_);
        const TextStyle style        = cell_text_style(context.theme, to_content);
        display_.clear();
        display_.reserve(columns.size());
        for (std::size_t c = 0; c < columns.size(); ++c)
        {
            const std::string& text    = c < cells.size() ? cells[c] : EmptyText;
            const Thickness    padding = owner_->lead_padding(c, base_padding, context.theme, row());
            const float        room    = std::max(0.0f, owner_->column_actual_width(c) - padding.horizontal());
            if (to_content)
            {
                display_.push_back(text);
                size.height = std::max(size.height,
                                       context.measurer.measure_wrapped(text, style, room).height + padding.vertical());
            }
            else
            {
                display_.push_back(trim_to_width(text, style, room, context.measurer));
            }
        }
        display_row_ = row();

        // The editor takes the whole cell past a tree row's indent and chevron, and a template cell
        // all but the side padding.
        const float cell_height = to_content ? Unbounded : size.height;
        const auto  cell_size   = [&](std::size_t c)
        {
            return Size{std::max(0.0f, owner_->column_actual_width(c) - owner_->tree_lead(c, row(), context.theme)),
                        cell_height};
        };
        if (const TableViewControl::RealizedRow* realized = owner_->realize_cells(row()))
        {
            for (std::size_t c = 0; c < realized->cells.size(); ++c)
            {
                if (realized->cells[c])
                {
                    const float width = template_rect(Rect{0.0f, 0.0f, owner_->column_actual_width(c), 0.0f},
                                                      owner_->lead_padding(c, base_padding, context.theme, row()),
                                                      owner_->tree_lead(c, row(), context.theme),
                                                      context.theme)
                                            .width;
                    size.height       = std::max(size.height,
                                                 realized->cells[c]->measure(Size{width, cell_height}, context).height);
                }
            }
        }
        if (editing())
        {
            size.height = std::max(size.height, owner_->editor_->measure(cell_size(owner_->edit_column_), context).height);
        }
        return to_content ? size : Size{size.width, available.height};
    }

    void arrange_override(const Rect& final_rect, const ArrangeContext& context) override
    {
        if (header())
        {
            if (Element* content = owner_->group_header_element(owner_->position_group(position_)))
            {
                content->arrange(Rect{header_content_left(final_rect.left(), context.theme),
                                      final_rect.top(),
                                      header_content_width(final_rect.width, context.theme),
                                      final_rect.height});
            }
            return;
        }
        const auto cell_rect = [&](std::size_t c)
        {
            return Rect{final_rect.left() + owner_->column_left(c),
                        final_rect.top(),
                        owner_->column_actual_width(c),
                        final_rect.height};
        };
        const Thickness padding = cell_padding(context.theme, owner_->row_height_);
        if (TableViewControl::RealizedRow* realized = owner_->realized(row()))
        {
            for (std::size_t c = 0; c < realized->cells.size(); ++c)
            {
                if (realized->cells[c])
                {
                    realized->cells[c]->arrange(template_rect(cell_rect(c),
                                                              owner_->lead_padding(c, padding, context.theme, row()),
                                                              owner_->tree_lead(c, row(), context.theme),
                                                              context.theme));
                }
            }
        }
        if (editing())
        {
            const Rect  cell = cell_rect(owner_->edit_column_);
            const float tree = owner_->tree_lead(owner_->edit_column_, row(), context.theme);
            owner_->editor_->arrange(Rect{cell.left() + tree, cell.top(), std::max(0.0f, cell.width - tree), cell.height});
        }
        for (std::size_t c = 0; c < cell_automation_.size(); ++c)
        {
            cell_automation_[c]->place(cell_rect(c));
        }
    }


private:
    [[nodiscard]] std::size_t row() const
    {
        return owner_->row_at(position_);
    }
    [[nodiscard]] bool header() const
    {
        return owner_->is_group_header(position_);
    }
    [[nodiscard]] bool editing() const
    {
        return owner_->editor_ != nullptr && owner_->edit_row_ == row() && owner_->edit_column_ < owner_->columns_.size();
    }
    [[nodiscard]] Rect chrome_rect() const
    {
        return bounds().inset(RowChromeInset);
    }
    // The last row's bottom line, where it would double the table's bottom border.
    [[nodiscard]] bool bottom_line_suppressed() const
    {
        return position_ + 1 == owner_->position_count() &&
               std::abs(bounds().bottom() - owner_->inner_rect().bottom()) < 0.5f;
    }
    [[nodiscard]] const std::vector<std::string>& cells_of(std::size_t row) const
    {
        return row < owner_->rows_.size() ? owner_->rows_[row] : EmptyRow;
    }

    void measure_group_header(float width, const MeasureContext& context) const
    {
        const GroupHeaderMetrics metrics = group_metrics(context.theme);
        const std::size_t        group   = owner_->position_group(position_);
        group_count_                     = group_count_text(owner_->group_size(group));
        count_width_          = std::ceil(context.measurer.measure(group_count_, cell_text_style(context.theme)).width);
        const float     room  = std::max(0.0f,
                                         width - metrics.left - metrics.right - metrics.gutter - metrics.key_gap -
                                             metrics.count_gap - count_width_);
        const TextStyle style = group_key_style(context.theme);
        group_label_          = trim_to_width(owner_->group_key(group), style, room, context.measurer);
        label_width_          = std::min(room, std::ceil(context.measurer.measure(group_label_, style).width));
        measured_group_       = group;
    }

    void render_group_header(Renderer& renderer, const Theme& theme) const
    {
        const GroupHeaderMetrics metrics  = group_metrics(theme);
        const std::size_t        group    = owner_->position_group(position_);
        const bool               enabled  = owner_->is_enabled();
        const bool               subtle   = detail::controls(theme).list_item_subtle_selection;
        const bool               contrast = fluent_contrast(theme);
        const bool               hot      = enabled && (hovered_ || pressed_);

        if (subtle)
        {
            // No band, and a rounded hover or press fill inset off the top and the bottom line.
            if (hot)
            {
                renderer.fill_rounded_rect(bounds().inset(GroupHeaderChromeInset),
                                           theme.corner_radius,
                                           pressed_ ? theme.palette.subtle_fill_tertiary
                                                    : theme.palette.subtle_fill_secondary);
            }
        }
        else if (contrast)
        {
            // A button face, ringed in Highlight under the pointer.
            renderer.fill_rounded_rect(bounds(), 0.0f, theme.button_normal.background);
            if (hot)
            {
                stroke_rounded_rect_inside(renderer,
                                           bounds().inset(GroupHeaderChromeInset),
                                           theme.corner_radius,
                                           theme.colors().selection,
                                           1.0f);
            }
        }
        else
        {
            // The era packs band it in their menu surface, like the column headers.
            renderer.fill_rounded_rect(bounds(), 0.0f, theme.surfaces.menu);
            if (hot)
            {
                renderer.fill_rounded_rect(bounds(),
                                           0.0f,
                                           theme.colors().control_fill_hover.with_alpha(TableViewHoverOverlayAlpha));
            }
        }

        const Color text     = !enabled   ? theme.colors().text_disabled
                               : subtle   ? theme.palette.text_fill_primary
                               : contrast ? theme.button_normal.text
                                          : theme.surfaces.menu_text;
        const float left     = bounds().left() + metrics.left;
        const bool  expanded = owner_->is_group_expanded(group);
        draw_disclosure(renderer,
                        theme,
                        expanded ? GroupExpandedGlyph : GroupCollapsedGlyph,
                        expanded ? ArrowDirection::Down : ArrowDirection::Right,
                        Rect{left, bounds().top(), metrics.gutter, bounds().height},
                        text,
                        GroupChevronGlyphSize);

        const bool  measured = measured_group_ == group;
        const float key_left = left + metrics.gutter + metrics.key_gap;
        if (const Element* content = owner_->group_header_element(group))
        {
            renderer.push_clip(bounds());
            content->render(renderer, theme);
            renderer.pop_clip();
        }
        else
        {
            draw_group_label(renderer, theme, text, key_left, measured);
        }

        // The bottom line shows unless the grid lines are off.
        const bool line = fluent_metrics(theme) ? owner_->grid_lines_ != TableViewGridLinesVisibility::None
                                                : owner_->wants_horizontal_lines();
        if (line && !bottom_line_suppressed())
        {
            renderer.stroke_line(Point{bounds().left(), bounds().bottom()},
                                 Point{bounds().right(), bounds().bottom()},
                                 grid_line_color(theme),
                                 1.0f);
        }
    }

    // Where a group header's template content goes: after the chevron, to the trailing padding.
    [[nodiscard]] static float header_content_left(float row_left, const Theme& theme)
    {
        const GroupHeaderMetrics metrics = group_metrics(theme);
        return row_left + metrics.left + metrics.gutter + metrics.key_gap;
    }
    [[nodiscard]] static float header_content_width(float row_width, const Theme& theme)
    {
        const GroupHeaderMetrics metrics = group_metrics(theme);
        return std::max(0.0f, row_width - metrics.left - metrics.right - metrics.gutter - metrics.key_gap);
    }

    void draw_group_label(Renderer& renderer, const Theme& theme, Color text, float key_left, bool measured) const
    {
        const GroupHeaderMetrics metrics = group_metrics(theme);
        const std::size_t        group   = owner_->position_group(position_);
        // A line of text 1 DIP above center, as in the cells.
        const float lift = fluent_metrics(theme) ? 2.0f : 0.0f;
        renderer.draw_text(measured ? group_label_ : owner_->group_key(group),
                           Rect{key_left, bounds().top(), measured ? label_width_ : 0.0f, bounds().height - lift},
                           text,
                           group_key_style(theme));
        if (measured)
        {
            // A disabled header's count is already in the disabled color.
            const float opacity = owner_->is_enabled() ? group_count_opacity(theme) : 1.0f;
            renderer.draw_text(group_count_,
                               Rect{key_left + label_width_ + metrics.count_gap,
                                    bounds().top(),
                                    count_width_,
                                    bounds().height - lift},
                               text.with_alpha(text.a * opacity),
                               cell_text_style(theme));
        }
    }

    static inline const std::vector<std::string> EmptyRow;

    // Whether `p` is on this tree row's chevron where it shows: in the lead cell, and out from
    // under the frozen columns. A deep indent pushes the chevron past the cell, where it is clipped.
    [[nodiscard]] bool on_chevron(Point p) const
    {
        return owner_->theme_ != nullptr && owner_->column_at(p.x) == owner_->lead_column() &&
               owner_->tree_gutter(row(), bounds(), *owner_->theme_).contains(p);
    }

    TableViewControl*                owner_;
    std::size_t                      position_;
    bool                             hovered_        = false;
    bool                             pressed_        = false;
    bool                             gutter_pressed_ = false;
    bool                             shift_          = false;
    bool                             ctrl_           = false;
    mutable std::vector<std::string> display_; // each cell's text, trimmed to its column
    mutable std::size_t              display_row_ = detail::NoIndex;
    // A group header's key, trimmed, and its count, with their widths.
    mutable std::string group_label_;
    mutable std::string group_count_;
    mutable float       label_width_    = 0.0f;
    mutable float       count_width_    = 0.0f;
    mutable std::size_t measured_group_ = detail::NoIndex;
    // The cells' automation nodes, built when a client first walks this row.
    mutable std::vector<std::unique_ptr<TableViewCellAutomation>> cell_automation_;
    mutable std::size_t                                           cell_row_ = detail::NoIndex; // the row they read
};

TableViewControl::TableViewControl() : list_(std::make_unique<VirtualListControl>())
{
    // A wheel turn or a scroll bar drag in the body: the pinned header and the cells follow.
    list_->scrolled_by_user_ = [this] { after_vertical_scroll(); };
    set_parent_of(*list_, this);
    // The rows are the table's own automation children, so the list between is left out.
    list_->set_accessibility(Accessibility{.decorative = true});
    list_->set_item_factory(
        [this](std::size_t i) -> std::unique_ptr<Element> { return std::make_unique<TableViewRow>(this, i); });
    list_->row_rebuilt_ = [](Element& before, Element& after)
    { static_cast<TableViewRow&>(after).take_cell_automation(static_cast<TableViewRow&>(before)); };
    list_->set_item_height(row_height_);
}

TableViewControl::~TableViewControl() = default;

// ---- content ----

void TableViewControl::set_columns(std::vector<TableViewColumn> columns)
{
    (void)close_edit(false);
    for (const std::unique_ptr<Element>& row : list_->items_)
    {
        static_cast<TableViewRow&>(*row).drop_cell_automation(); // a cell is another column's now
    }
    columns_ = std::move(columns);
    column_order_.resize(columns_.size());
    std::iota(column_order_.begin(), column_order_.end(), std::size_t{0});
    drag_ = ColumnDrag{};
    slides_.clear();
    release_star_holds();
    header_text_.clear(); // trimmed again by the next arrange()
    natural_widths_.clear();
    actual_widths_.clear();
    column_lefts_.clear();
    sort_column_    = detail::NoIndex;
    sort_direction_ = TableViewSortDirection::None;
    resizing_       = detail::NoIndex;
    pressed_header_ = detail::NoIndex;
    hovered_header_ = detail::NoIndex;
    header_down_    = detail::NoIndex;
    header_cursor_  = detail::NoIndex;
    current_column_ = detail::NoIndex;
    clear_cells();
    apply_sort();
    refresh_rows();
}

void TableViewControl::set_rows(std::vector<std::vector<std::string>> rows)
{
    replace_rows(std::move(rows), {});
}

void TableViewControl::replace_rows(std::vector<std::vector<std::string>> rows,
                                    std::vector<std::size_t>              selected,
                                    const CollectionChange*               change)
{
    // Where row `row` went in `change`, or NoIndex when it was removed (or there is no change to
    // follow).
    const bool follow  = change != nullptr && change->kind != CollectionChangeKind::Reset;
    const auto carried = [&](std::size_t row)
    {
        if (!follow || row == detail::NoIndex)
        {
            return detail::NoIndex;
        }
        std::vector<std::size_t> one{row};
        detail::carry_selection(one, *change);
        return one.empty() ? detail::NoIndex : one.front();
    };
    // Every row is filtered and sorted again below, so the rows an open edit held still need no
    // shaping of their own when it closes; their indices belong to the old rows, too.
    held_rows_.clear();
    held_regroup_ = false;
    held_reshape_ = false;
    // A row added or removed elsewhere (a live log, search results) keeps a half-typed edit open.
    if (const std::size_t edit_row = carried(edit_row_); editor_ != nullptr && edit_row != detail::NoIndex)
    {
        edit_row_ = edit_row;
    }
    else
    {
        (void)close_edit(false);
    }
    std::size_t cursor = carried(cursor_);
    std::size_t anchor = carried(anchor_);
    closed_row_        = carried(closed_row_);
    tab_neighbour_     = carried(tab_neighbour_);
    // The rows whose ring is fading in go where their rows went.
    if (follow)
    {
        detail::carry_selection(fading_rows_, *change);
    }
    else
    {
        fading_rows_.clear();
    }
    clear_cells();
    if (!follow)
    {
        release_star_holds(); // a new collection
    }
    rows_ = std::move(rows);
    run_filter();
    apply_sort();
    std::erase_if(selected, [this](std::size_t row) { return !row_shown_by_filter(row); });
    std::ranges::sort(selected);
    selected.erase(std::ranges::unique(selected).begin(), selected.end());
    if (selection_mode_ == SelectionMode::None)
    {
        selected.clear();
    }
    else if (selection_mode_ == SelectionMode::Single && selected.size() > 1)
    {
        selected.resize(1);
    }
    cursor             = row_shown_by_filter(cursor) ? cursor : detail::NoIndex;
    anchor             = row_shown_by_filter(anchor) ? anchor : detail::NoIndex;
    const bool changed = selected != selection_;
    selection_         = std::move(selected);
    cursor_            = cursor != detail::NoIndex ? cursor : selection_.empty() ? detail::NoIndex : selection_.front();
    anchor_            = anchor != detail::NoIndex ? anchor : cursor_;
    cursor_header_     = detail::NoIndex;
    std::erase_if(fading_rows_, [this](std::size_t row) { return !is_row_selected(row); });
    lift_cursor_out_of_collapse();
    list_->set_item_count(order_.size());
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    if (changed && on_selection_changed_)
    {
        on_selection_changed_(selected_row());
    }
    // An edit kept open on a row the filter hides now closes, as refresh_filter() closes it.
    close_hidden_edit();
}

void TableViewControl::set_size_rows_to_content(bool on)
{
    if (on == size_rows_to_content_)
    {
        return;
    }
    size_rows_to_content_ = on;
    list_->set_size_items_to_content(on);
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

void TableViewControl::set_row_height(float height)
{
    row_height_    = height;
    header_height_ = height;
    list_->set_item_height(height);
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

void TableViewControl::enabled_changed()
{
    if (!is_enabled())
    {
        cancel_resize();
        cancel_column_drag();
        (void)close_edit(false);
    }
    mark_dirty(DirtyFlags::Visual);
}

void TableViewControl::focus_changed(bool focused)
{
    if (edit_target_ != nullptr)
    {
        set_focused_of(*edit_target_, focused);
    }
    // Focus leaving commits, once it has settled: a press elsewhere in the table hands focus
    // straight back, which must not close the edit it just opened.
    focus_commit_pending_ = !focused && editor_ != nullptr;
    mark_dirty(DirtyFlags::Visual);
    update_ghost(true);
}

void TableViewControl::set_empty_content(std::unique_ptr<Element> content)
{
    detail::retire(std::exchange(empty_content_, std::move(content))); // its own handler may replace it
    if (empty_content_)
    {
        set_parent_of(*empty_content_, this);
    }
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

void TableViewControl::refresh_rows()
{
    // The realized rows show other rows now: realize them again, trimmed to their columns.
    list_->set_item_count(order_.size());
    list_->set_scroll_offset(list_->scroll_offset());
    prune_cells();
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

// ---- template cells ----

void TableViewControl::set_cell_factory(CellFactory factory)
{
    (void)close_edit(false);
    clear_cells();
    cell_factory_ = std::move(factory);
    refresh_rows();
}

TableViewControl::RealizedRow* TableViewControl::realized(std::size_t row) const
{
    for (RealizedRow& entry : realized_)
    {
        if (entry.row == row)
        {
            return &entry;
        }
    }
    return nullptr;
}

// Measure (for an Auto column) and the row's own measure realize the cells; the result is only
// good until the next call, which may grow realized_.
TableViewControl::RealizedRow* TableViewControl::realize_cells(std::size_t row) const
{
    if (!cell_factory_ || row >= rows_.size())
    {
        return nullptr;
    }
    if (RealizedRow* entry = realized(row))
    {
        return entry;
    }
    // Kept even when every cell is text, so the factory is asked once per row in view.
    RealizedRow entry;
    entry.row = row;
    entry.cells.resize(columns_.size());
    auto* self = const_cast<TableViewControl*>(this); // NOLINT(cppcoreguidelines-pro-type-const-cast): realized_ is a cache
    for (std::size_t c = 0; c < columns_.size(); ++c)
    {
        if (columns_[c].visible) // a hidden column's cell is built when it shows
        {
            entry.cells[c] = cell_factory_(row, c);
        }
        if (entry.cells[c])
        {
            set_parent_of(*entry.cells[c], self);
        }
    }
    realized_.push_back(std::move(entry));
    return &realized_.back();
}

void TableViewControl::realize_column(std::size_t column, bool visible)
{
    for (RealizedRow& entry : realized_)
    {
        if (column >= entry.cells.size())
        {
            continue;
        }
        if (!visible)
        {
            if (entry.cells[column])
            {
                // A hidden column keeps no focus stop: the focus inside it moves to the table.
                if (entry.cells[column]->has_focus_within() && !focus())
                {
                    if (Window* const win = window())
                    {
                        win->blur();
                    }
                }
                retired_.push_back(std::move(entry.cells[column]));
            }
        }
        else if (!entry.cells[column] && cell_factory_ && entry.row < rows_.size())
        {
            entry.cells[column] = cell_factory_(entry.row, column);
            if (entry.cells[column])
            {
                set_parent_of(*entry.cells[column], this);
            }
        }
    }
}

void TableViewControl::set_group_header_factory(GroupHeaderFactory factory)
{
    group_header_factory_ = std::move(factory);
    retire_group_headers();
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

Element* TableViewControl::group_header_element(std::size_t group) const
{
    for (const auto& [key, content] : realized_headers_)
    {
        if (key == group)
        {
            return content.get();
        }
    }
    return nullptr;
}

Element* TableViewControl::realize_group_header(std::size_t group) const
{
    if (!group_header_factory_ || group >= groups_.size())
    {
        return nullptr;
    }
    if (Element* content = group_header_element(group))
    {
        return content;
    }
    std::unique_ptr<Element> content = group_header_factory_(group);
    if (!content)
    {
        return nullptr;
    }
    set_parent_of(*content, const_cast<TableViewControl*>(this)); // NOLINT(cppcoreguidelines-pro-type-const-cast): a cache
    realized_headers_.emplace_back(group, std::move(content));
    return realized_headers_.back().second.get();
}

void TableViewControl::retire_group_headers()
{
    for (auto& entry : realized_headers_)
    {
        retired_.push_back(std::move(entry.second));
    }
    realized_headers_.clear();
}

Element* TableViewControl::cell_element(std::size_t row, std::size_t column) const
{
    const RealizedRow* entry = realized(row);
    return entry != nullptr && column < entry->cells.size() ? entry->cells[column].get() : nullptr;
}

// Drops the cells of the rows that left the view; a cell holding focus stays, as a focused element
// stays realized in a ForEach.
void TableViewControl::prune_cells()
{
    const std::size_t first = list_->first_visible_index();
    const std::size_t last  = first + list_->visible_count();
    std::erase_if(realized_headers_,
                  [&](auto& entry)
                  {
                      const std::size_t position = entry.first < groups_.size() ? groups_[entry.first].header : detail::NoIndex;
                      if ((position != detail::NoIndex && position >= first && position < last) ||
                          entry.second->has_focus_within())
                      {
                          return false;
                      }
                      retired_.push_back(std::move(entry.second));
                      return true;
                  });
    if (realized_.empty())
    {
        return;
    }
    std::erase_if(realized_,
                  [&](RealizedRow& entry)
                  {
                      const std::size_t position = row_position(entry.row);
                      if (position != detail::NoIndex && position >= first && position < last)
                      {
                          return false;
                      }
                      if (std::ranges::any_of(entry.cells,
                                              [](const std::unique_ptr<Element>& cell)
                                              { return cell && cell->has_focus_within(); }))
                      {
                          return false;
                      }
                      for (std::unique_ptr<Element>& cell : entry.cells)
                      {
                          if (cell)
                          {
                              retired_.push_back(std::move(cell));
                          }
                      }
                      return true;
                  });
}

void TableViewControl::clear_cells()
{
    retire_group_headers();
    for (RealizedRow& entry : realized_)
    {
        for (std::unique_ptr<Element>& cell : entry.cells)
        {
            if (cell)
            {
                retired_.push_back(std::move(cell));
            }
        }
    }
    realized_.clear();
}

// ---- editing ----

void TableViewControl::set_read_only(bool read_only)
{
    if (read_only_ == read_only)
    {
        return;
    }
    read_only_ = read_only;
    if (read_only && !commit_edit())
    {
        (void)cancel_edit();
    }
    mark_dirty(DirtyFlags::Visual);
}

void TableViewControl::set_cell_editor_factory(CellFactory factory)
{
    editor_factory_ = std::move(factory);
}

bool TableViewControl::column_editable(std::size_t column) const
{
    return !read_only_ && column < columns_.size() && !columns_[column].read_only && columns_[column].visible;
}

std::size_t TableViewControl::first_editable_column() const
{
    for (const std::size_t c : column_order_)
    {
        if (column_editable(c))
        {
            return c;
        }
    }
    return detail::NoIndex;
}

const std::string& TableViewControl::cell_text(std::size_t row, std::size_t column) const
{
    return row < rows_.size() && column < rows_[row].size() ? rows_[row][column] : EmptyText;
}

void TableViewControl::set_cell_text(std::size_t row, std::size_t column, std::string text)
{
    if (row >= rows_.size())
    {
        return;
    }
    if (rows_[row].size() <= column)
    {
        rows_[row].resize(column + 1);
    }
    rows_[row][column] = std::move(text);
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual); // the row trims its text in measure()
}

void TableViewControl::update_row(std::size_t row, std::vector<std::string> cells, std::optional<std::string> group_key)
{
    if (row >= rows_.size())
    {
        return;
    }
    rows_[row] = std::move(cells);
    // Its template cells were built from the item it had, so they are built again from this one.
    if (RealizedRow* entry = realized(row))
    {
        for (std::size_t c = 0; c < entry->cells.size(); ++c)
        {
            if (entry->cells[c])
            {
                retired_.push_back(std::move(entry->cells[c]));
                entry->cells[c] = cell_factory_ ? cell_factory_(row, c) : nullptr;
                if (entry->cells[c])
                {
                    set_parent_of(*entry->cells[c], this);
                }
            }
        }
    }
    bool regroup = false;
    if (group_key && row < group_keys_.size() && group_keys_[row] != *group_key)
    {
        group_keys_[row] = std::move(*group_key);
        regroup          = grouping_enabled_; // a key only places a row while grouped
    }
    if (editor_ != nullptr)
    {
        // An open edit holds the rows still; the row is filtered and moves when it closes.
        held_rows_.push_back(row);
        held_regroup_ = held_regroup_ || regroup;
    }
    else
    {
        reshape_changed({row}, regroup);
    }
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

void TableViewControl::reshape_changed(const std::vector<std::size_t>& rows, bool regroup)
{
    // The filter is asked about changed rows again, with live shaping or without.
    bool refiltered = false;
    if (filter_enabled_ && row_filter_)
    {
        for (const std::size_t row : rows)
        {
            if (row < passes_.size())
            {
                const unsigned char passes = row_filter_(row) ? 1 : 0;
                refiltered                 = refiltered || passes != passes_[row];
                passes_[row]               = passes;
            }
        }
    }
    if (!live_shaping_ && !regroup && !refiltered)
    {
        return;
    }
    // The keyboard's row stays in view when it moves, unless the user scrolled away from it.
    const bool follow = cursor_ != detail::NoIndex && std::ranges::find(rows, cursor_) != rows.end() &&
                        position_in_view(row_position(cursor_));
    // The rows move to where the sort, the filter and the grouping put them now; the selection
    // stays on them while they show.
    reshape_rows();
    if (follow)
    {
        scroll_into_view(row_position(cursor_));
    }
    if (refiltered)
    {
        drop_hidden_selection();
    }
}

void TableViewControl::set_live_shaping(bool on)
{
    if (live_shaping_ == on)
    {
        return;
    }
    live_shaping_ = on;
    if (on && editor_ != nullptr)
    {
        held_reshape_ = true; // an open edit holds the rows still until it closes
    }
    else if (on)
    {
        reshape_rows();
    }
}

void TableViewControl::set_current_column(std::size_t column)
{
    if (columns_.empty())
    {
        return;
    }
    current_column_ = std::min(column, columns_.size() - 1);
    scroll_column_into_view(current_column_);
    mark_dirty(DirtyFlags::Visual);
}

void TableViewControl::scroll_column_into_view(std::size_t column)
{
    // A column moved or resized since the last layout is scrolled to where it is now.
    if (inner_rect().width > 0.0f)
    {
        resolve_columns(view_width());
    }
    if (column >= column_lefts_.size() || column >= actual_widths_.size() || column_pinned(column))
    {
        return;
    }
    const float frozen   = frozen_width();
    const float trailing = trailing_frozen_width();
    const float left     = column_lefts_[column];
    const float right    = left + actual_widths_[column];
    float       offset   = horizontal_offset_;
    if (left < offset + frozen)
    {
        offset = left - frozen;
    }
    else if (right > offset + view_width() - trailing)
    {
        offset = right - view_width() + trailing;
    }
    set_horizontal_offset(offset);
}

std::size_t TableViewControl::column_at(float x) const
{
    const float frozen_edge   = scrolling_left();
    const float trailing_edge = scrolling_right();
    for (std::size_t c = 0; c < columns_.size() && c < actual_widths_.size(); ++c)
    {
        const float left = inner_rect().left() + column_left(c);
        if (!column_pinned(c) && (x < frozen_edge || x >= trailing_edge))
        {
            continue; // under a frozen band
        }
        if (x >= left && x < left + actual_widths_[c])
        {
            return c;
        }
    }
    return detail::NoIndex;
}

bool TableViewControl::begin_edit(std::size_t row, std::size_t column)
{
    if (!is_enabled() || row >= rows_.size() || row_position(row) == detail::NoIndex || !column_editable(column))
    {
        return false;
    }
    if (editor_ != nullptr)
    {
        if (row == edit_row_ && column == edit_column_)
        {
            return true;
        }
        if (!commit_edit())
        {
            return false;
        }
    }
    current_column_ = column;
    if (on_beginning_edit_ && detail::canceled(on_beginning_edit_(TableViewCellArgs{.row = row, .column = column})))
    {
        return false;
    }

    // The column's own editor first, as an editing cell wins over the text column's TextBox;
    // a template cell has no text to fall back to, so without one it is not editable.
    std::unique_ptr<Element> editor = editor_factory_ ? editor_factory_(row, column) : nullptr;
    TextBoxControl*          box    = nullptr;
    if (!editor)
    {
        const RealizedRow* cells = realize_cells(row);
        if (cells != nullptr && column < cells->cells.size() && cells->cells[column])
        {
            return false;
        }
        // Matches the display cell, so opening the editor neither moves the text nor grows the row.
        auto text_box = std::make_unique<TextBoxControl>(cell_text(row, column));
        text_box->set_uses_theme_min_height(false);
        text_box->set_font_weight(FontWeight::Regular);
        box    = text_box.get();
        editor = std::move(text_box);
    }
    set_parent_of(*editor, this);
    editor->set_vertical_alignment(Alignment::Center);
    editor_      = std::move(editor);
    edit_box_    = box;
    edit_row_    = row;
    edit_column_ = column;
    std::vector<Element*> stops;
    editor_->collect_focusables(stops);
    edit_target_ = stops.empty() ? nullptr : stops.front();
    if (box != nullptr)
    {
        // Select all, as the platform grid does, so the first keystroke replaces the value.
        set_focused_of(*box, true);
        box->handle_key(KeyEvent{.key = Key::A, .action = KeyAction::Down, .modifiers = {.ctrl = true}});
        set_focused_of(*box, is_focused());
    }
    else if (edit_target_ != nullptr && is_focused())
    {
        set_focused_of(*edit_target_, true);
    }
    cursor_        = row;
    cursor_header_ = detail::NoIndex;
    scroll_into_view(row_position(row));
    scroll_column_into_view(column);
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    return true;
}

bool TableViewControl::takes_tab_key() const
{
    return editor_ != nullptr;
}

void TableViewControl::tab_edit(bool forward)
{
    const std::size_t columns = columns_.size();
    std::size_t       place   = column_display_index(edit_column_); // walked in display order
    // The shown row after the edited one (before it, going back), carried through any rows the
    // commit adds or removes, for when the commit hides the edited row.
    tab_neighbour_ = detail::NoIndex;
    if (const std::size_t at = row_position(edit_row_); at != detail::NoIndex)
    {
        if (forward)
        {
            for (std::size_t p = at + 1; p < order_.size() && tab_neighbour_ == detail::NoIndex; ++p)
            {
                tab_neighbour_ = order_[p]; // a group header's place holds no row
            }
        }
        else
        {
            for (std::size_t p = at; p-- > 0 && tab_neighbour_ == detail::NoIndex;)
            {
                tab_neighbour_ = order_[p];
            }
        }
    }
    (void)commit_edit();
    const std::size_t neighbour = std::exchange(tab_neighbour_, detail::NoIndex);
    if (editor_ != nullptr)
    {
        return; // rejected and still open, or on_cell_edited opened an editor of its own
    }
    // Live shaping may have moved the row, so the walk starts where it is now. One the filter
    // hid leaves its place to the row after it.
    std::size_t position = row_position(closed_row_);
    bool        step     = true;
    if (position == detail::NoIndex)
    {
        position = row_position(neighbour); // none: nothing to go on to
        place    = forward ? 0 : columns - 1;
        step     = false;
    }
    // The next or previous editable cell in view order, wrapping onto the rows around.
    while (position < order_.size() && columns > 0)
    {
        if (!step)
        {
            step = true;
        }
        else if (forward)
        {
            if (++place >= columns)
            {
                place = 0;
                ++position;
            }
        }
        else if (place-- == 0)
        {
            place = columns - 1;
            if (position-- == 0)
            {
                break;
            }
        }
        if (position >= order_.size())
        {
            break;
        }
        const std::size_t column = column_at_display(place);
        const std::size_t row    = order_[position];
        if (row == detail::NoIndex || !column_editable(column))
        {
            continue;
        }
        cursor_header_ = detail::NoIndex;
        cursor_moved(position, false, false); // the selection follows as on Up and Down
        if (begin_edit(row_at(position), column))
        {
            return;
        }
    }
    // Past the last editable cell, or before the first: focus moves on.
    if (Window* host = window())
    {
        if (forward)
        {
            host->focus_next();
        }
        else
        {
            host->focus_previous();
        }
    }
}

bool TableViewControl::commit_edit()
{
    return close_edit(true);
}

bool TableViewControl::cancel_edit()
{
    return close_edit(false);
}

bool TableViewControl::close_edit(bool commit)
{
    if (editor_ == nullptr)
    {
        return false;
    }
    std::size_t    row     = edit_row_;
    std::size_t    column  = edit_column_;
    const Element* editing = editor_.get();
    std::string    text;
    if (commit)
    {
        text        = edit_box_ != nullptr ? edit_box_->text() : cell_text(row, column);
        closed_row_ = row; // where a Tab goes on from when the handler closes the edit itself
        // A commit the handler itself causes closes the edit without asking it again.
        if (on_cell_edited_ && !committing_)
        {
            committing_         = true;
            const bool rejected = detail::canceled(
                on_cell_edited_(TableViewCellEditArgs{.row = row, .column = column, .text = text}));
            committing_ = false;
            if (rejected)
            {
                return false; // rejected: the editor stays open
            }
        }
        if (editor_.get() != editing)
        {
            return true; // the handler closed it itself, or opened another
        }
        // Rows the handler added or removed carried the edit along: it closes where it is now.
        row    = edit_row_;
        column = edit_column_;
    }
    // The table holds focus throughout, so the editor is never Window's focused element; a popup it
    // opened may still be listed, though, so it goes with the next layout.
    if (edit_target_ != nullptr)
    {
        set_focused_of(*edit_target_, false);
    }
    retired_.push_back(std::move(editor_));
    closed_row_           = row;
    edit_target_          = nullptr;
    edit_box_             = nullptr;
    edit_row_             = detail::NoIndex;
    edit_column_          = detail::NoIndex;
    focus_commit_pending_ = false;
    if (commit)
    {
        set_cell_text(row, column, std::move(text));
    }
    // The rows the edit held still and the edited one are filtered again, and under live shaping
    // move, now.
    std::vector<std::size_t> held    = std::exchange(held_rows_, {});
    const bool               regroup = std::exchange(held_regroup_, false);
    const bool               reshape = std::exchange(held_reshape_, false);
    if (commit)
    {
        held.push_back(row);
    }
    if (!held.empty())
    {
        reshape_changed(held, regroup);
    }
    else if (reshape && live_shaping_)
    {
        reshape_rows();
    }
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    return true;
}

void TableViewControl::cell_pressed(std::size_t position, float x, int click_count)
{
    if (!is_enabled())
    {
        return;
    }
    const std::size_t row    = row_at(position);
    const std::size_t column = column_at(x);
    if (row == detail::NoIndex || column == detail::NoIndex)
    {
        return;
    }
    // A press in the open editor is the user placing the caret, not a move.
    if (editor_ != nullptr && row == edit_row_ && column == edit_column_)
    {
        return;
    }
    // The current cell moves even when the edit is refused, so a later F2 edits the cell pointed at.
    current_column_ = column;
    mark_dirty(DirtyFlags::Visual);
    if (click_count >= 2)
    {
        // The press bubbles on up to this table, which must not take it for one outside the edit.
        opened_by_press_ = begin_edit(row, column);
    }
}

// ---- grouping ----

void TableViewControl::set_group_keys(std::vector<std::string> keys)
{
    store_group_keys(std::move(keys));
    apply_sort();
    refresh_rows();
}

void TableViewControl::store_group_keys(std::vector<std::string> keys)
{
    group_keys_    = std::move(keys);
    cursor_header_ = detail::NoIndex;
}

void TableViewControl::set_sticky_group_headers(bool sticky)
{
    if (sticky_headers_ == sticky)
    {
        return;
    }
    sticky_headers_ = sticky;
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

void TableViewControl::update_sticky_header()
{
    sticky_rect_ = Rect{};
    if (!sticky_headers_ || groups_.empty() || measurer_ == nullptr || theme_ == nullptr || order_.empty())
    {
        detail::retire(std::move(sticky_row_));
        sticky_position_ = detail::NoIndex;
        return;
    }
    const Rect        body   = list_->viewport_rect();
    const float       offset = list_->scroll_offset();
    const std::size_t top    = std::min(list_->index_at(offset), order_.size() - 1);
    const std::size_t group  = position_group(top);
    if (group >= groups_.size() || groups_[group].header >= order_.size())
    {
        detail::retire(std::move(sticky_row_));
        sticky_position_ = detail::NoIndex;
        return;
    }
    const std::size_t header = groups_[group].header;
    const float       height = list_->item_extent(header);
    if (body.top() + list_->item_top(header) - offset >= body.top())
    {
        return; // the header itself is at the top
    }
    // Pinned at the top until the next group's header pushes it up.
    float y = body.top();
    if (group + 1 < groups_.size() && groups_[group + 1].header < order_.size())
    {
        y = std::min(y, body.top() + list_->item_top(groups_[group + 1].header) - offset - height);
    }
    if (!sticky_row_ || sticky_position_ != header)
    {
        detail::retire(std::exchange(sticky_row_, std::make_unique<TableViewRow>(this, header)));
        set_parent_of(*sticky_row_, this);
        sticky_position_ = header;
    }
    (void)sticky_row_->measure(Size{body.width, height}, *measurer_, *theme_);
    sticky_rect_ = Rect{body.left(), y, body.width, height};
    sticky_row_->arrange(sticky_rect_);
}

void TableViewControl::set_grouping_enabled(bool enabled)
{
    if (grouping_enabled_ == enabled)
    {
        return;
    }
    grouping_enabled_ = enabled;
    cursor_header_    = detail::NoIndex;
    apply_sort();
    refresh_rows();
}

const std::string& TableViewControl::group_key(std::size_t group) const
{
    return group < groups_.size() ? groups_[group].key : EmptyText;
}

void TableViewControl::set_group_expanded(std::size_t group, bool expanded)
{
    if (group >= groups_.size() || groups_[group].expanded == expanded)
    {
        return;
    }
    const std::string key = groups_[group].key;
    if (expanded)
    {
        std::erase(collapsed_, key);
    }
    else
    {
        collapsed_.push_back(key);
        // An edit over a row about to be hidden closes first.
        if (editor_ != nullptr && row_group(edit_row_) == group && !commit_edit())
        {
            (void)cancel_edit();
        }
        const std::size_t keyed = selection_mode_ == SelectionMode::Single && first_selected_row() != detail::NoIndex
                                      ? first_selected_row()
                                      : cursor_;
        if (cursor_header_ == detail::NoIndex && keyed != detail::NoIndex && row_group(keyed) == group)
        {
            cursor_header_ = group;
        }
    }
    apply_sort();
    refresh_rows();
}

void TableViewControl::expand_all_groups()
{
    if (collapsed_.empty())
    {
        return;
    }
    collapsed_.clear();
    apply_sort();
    refresh_rows();
}

void TableViewControl::collapse_all_groups()
{
    for (std::size_t g = 0; g < groups_.size(); ++g)
    {
        set_group_expanded(g, false);
    }
}

void TableViewControl::toggle_group(std::size_t group)
{
    set_group_expanded(group, !is_group_expanded(group));
}

void TableViewControl::group_header_clicked(std::size_t position)
{
    const std::size_t group = position_group(position);
    if (!is_enabled() || group == detail::NoIndex)
    {
        return;
    }
    if (editor_ != nullptr && !commit_edit())
    {
        return;
    }
    cursor_header_ = group;
    toggle_group(group);
}

// ---- columns ----

void TableViewControl::set_column_width(std::size_t column, TableViewColumnWidth width)
{
    if (column < columns_.size() && columns_[column].width != width)
    {
        release_star_holds();
    }
    apply_column_width(column, width);
}

void TableViewControl::apply_column_width(std::size_t column, TableViewColumnWidth width)
{
    if (column >= columns_.size() || columns_[column].width == width)
    {
        return;
    }
    columns_[column].width = width;
    if (size_rows_to_content_)
    {
        list_->forget_item_heights(); // the text rewraps in the new width
    }
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

void TableViewControl::set_column_visible(std::size_t column, bool visible)
{
    if (column >= columns_.size() || columns_[column].visible == visible)
    {
        return;
    }
    if (!visible && editor_ != nullptr && edit_column_ == column && !commit_edit())
    {
        (void)cancel_edit();
    }
    if (resizing_ == column)
    {
        cancel_resize();
    }
    // A drag's slots were taken among the columns shown before.
    if (drag_.dragging || drag_.column == column)
    {
        cancel_column_drag();
    }
    columns_[column].visible = visible;
    realize_column(column, visible);
    release_star_holds();
    if (header_cursor_ == column && !visible)
    {
        header_cursor_ = next_actionable_header(column, true);
        if (header_cursor_ == detail::NoIndex)
        {
            header_cursor_ = next_actionable_header(column, false);
        }
    }
    if (current_column_ == column && !visible)
    {
        // The current column moves to the shown column after it, else the one before.
        const std::size_t at   = column_display_index(column);
        std::size_t       next = detail::NoIndex;
        for (std::size_t p = at + 1; p < column_order_.size() && next == detail::NoIndex; ++p)
        {
            next = columns_[column_order_[p]].visible ? column_order_[p] : detail::NoIndex;
        }
        for (std::size_t p = std::min(at, column_order_.size()); p-- > 0 && next == detail::NoIndex;)
        {
            next = columns_[column_order_[p]].visible ? column_order_[p] : detail::NoIndex;
        }
        current_column_ = next;
    }
    if (size_rows_to_content_)
    {
        list_->forget_item_heights();
    }
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

void TableViewControl::set_column_frozen(std::size_t column, bool frozen)
{
    if (column >= columns_.size() || columns_[column].frozen == frozen)
    {
        return;
    }
    columns_[column].frozen = frozen;
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual); // the template cells move with it
}

void TableViewControl::set_column_frozen_trailing(std::size_t column, bool frozen)
{
    if (column >= columns_.size() || columns_[column].frozen_trailing == frozen)
    {
        return;
    }
    columns_[column].frozen_trailing = frozen;
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

void TableViewControl::set_can_user_resize_columns(bool can)
{
    can_user_resize_columns_ = can;
    if (!can)
    {
        resizing_ = detail::NoIndex;
    }
    mark_dirty(DirtyFlags::Visual);
}

void TableViewControl::set_horizontal_offset(float offset)
{
    offset = std::clamp(offset, 0.0f, horizontal_extent());
    if (offset == horizontal_offset_)
    {
        return;
    }
    horizontal_offset_ = offset;
    hbar_.notify_activity();
    // Layout too while there are template cells, an editor or automation nodes: they are arranged
    // at their columns.
    mark_dirty(realized_.empty() && editor_ == nullptr && !header_automation_
                   ? DirtyFlags::Visual
                   : DirtyFlags::Layout | DirtyFlags::Visual);
}

// ---- column order ----

bool TableViewControl::move_column(std::size_t column, std::size_t display_index)
{
    if (column >= columns_.size())
    {
        return false;
    }
    const std::size_t from = column_display_index(column);
    const std::size_t to   = std::min(display_index, column_order_.size() - 1);
    if (from == to)
    {
        return false;
    }
    cancel_column_drag();
    column_order_.erase(column_order_.begin() + static_cast<std::ptrdiff_t>(from));
    column_order_.insert(column_order_.begin() + static_cast<std::ptrdiff_t>(to), column);
    release_star_holds();
    if (header_cursor_ != detail::NoIndex)
    {
        scroll_column_into_view(header_cursor_);
    }
    // Layout: the template cells, the editor and the automation nodes are arranged at their columns.
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
    return true;
}

void TableViewControl::set_can_user_reorder_columns(bool can)
{
    if (can_user_reorder_columns_ == can)
    {
        return;
    }
    can_user_reorder_columns_ = can;
    cancel_column_drag();
    if (header_cursor_ != detail::NoIndex && !header_actionable(header_cursor_))
    {
        header_cursor_ = next_actionable_header(header_cursor_, true);
    }
    mark_dirty(DirtyFlags::Visual);
}

std::vector<unsigned char> TableViewControl::pin_bands(const std::vector<std::size_t>& order) const
{
    // Hidden columns take no part in the runs, and have no band.
    std::vector<unsigned char> bands(columns_.size(), 0);
    std::size_t                lead = 0;
    for (; lead < order.size() && (!columns_[order[lead]].visible || columns_[order[lead]].frozen); ++lead)
    {
        bands[order[lead]] = columns_[order[lead]].visible ? 1 : 0;
    }
    for (std::size_t p = order.size(); p-- > lead;)
    {
        if (!columns_[order[p]].visible)
        {
            continue;
        }
        if (!columns_[order[p]].frozen_trailing)
        {
            break;
        }
        bands[order[p]] = 2;
    }
    return bands;
}

bool TableViewControl::move_keeps_bands(std::size_t column, std::size_t to) const
{
    std::vector<std::size_t> moved = column_order_;
    moved.erase(moved.begin() + static_cast<std::ptrdiff_t>(column_display_index(column)));
    moved.insert(moved.begin() + static_cast<std::ptrdiff_t>(std::min(to, moved.size())), column);
    return pin_bands(moved) == pin_bands(column_order_);
}

TableViewControl::ReorderSlots TableViewControl::reorder_slots(std::size_t column, bool full_range) const
{
    ReorderSlots slots;
    if (!can_user_reorder_columns_ || column >= columns_.size() || !columns_[column].visible)
    {
        return slots;
    }
    for (const std::size_t c : column_order_)
    {
        if (c == column)
        {
            slots.own = slots.others.size();
        }
        else if (columns_[c].visible)
        {
            slots.others.push_back(c);
        }
    }
    slots.min = slots.max = slots.own;
    const auto allowed = [&](std::size_t slot) { return move_keeps_bands(column, slot_target(column, slots, slot)); };
    while (slots.min > 0 && allowed(slots.min - 1))
    {
        --slots.min;
        if (!full_range)
        {
            break;
        }
    }
    while (slots.max < slots.others.size() && allowed(slots.max + 1))
    {
        ++slots.max;
        if (!full_range)
        {
            break;
        }
    }
    return slots;
}

std::size_t TableViewControl::slot_target(std::size_t column, const ReorderSlots& slots, std::size_t slot) const
{
    // Slot k is just before others[k], the last one just after the last of them; the target counts
    // the columns without the moving one, hidden ones included.
    if (slots.others.empty())
    {
        return column_display_index(column);
    }
    const bool        last  = slot >= slots.others.size();
    const std::size_t index = column_display_index(slots.others[last ? slots.others.size() - 1 : slot]);
    const std::size_t from  = column_display_index(column);
    return (index > from ? index - 1 : index) + (last ? 1 : 0);
}

bool TableViewControl::reorder_to_slot(std::size_t column, std::size_t slot)
{
    // A move never commits an open edit on its own.
    if (editor_ != nullptr)
    {
        return false;
    }
    const ReorderSlots slots = reorder_slots(column, true);
    if (slot == slots.own || slot < slots.min || slot > slots.max)
    {
        return false;
    }
    const std::size_t from = column_display_index(column);
    if (!move_column(column, slot_target(column, slots, slot)))
    {
        return false;
    }
    if (on_column_reordered_)
    {
        on_column_reordered_(
            TableViewColumnReorderedArgs{.column = column, .old_index = from, .new_index = column_display_index(column)});
    }
    return true;
}

std::size_t TableViewControl::drag_slot() const
{
    // A header is passed once the pointer is in it.
    std::size_t slot = drag_.min_slot;
    for (std::size_t k = drag_.min_slot; k < drag_.max_slot && k < drag_.others.size(); ++k)
    {
        const std::size_t c     = drag_.others[k];
        const float       left  = inner_rect().left() + column_left(c);
        const float       right = left + column_actual_width(c);
        slot += (k < drag_.own_slot ? drag_.pointer_x >= right : drag_.pointer_x > left) ? 1 : 0;
    }
    return slot;
}

float TableViewControl::drag_left() const
{
    const std::size_t c     = drag_.column;
    const float       left  = inner_rect().left() + column_left(c);
    const float       width = column_actual_width(c);
    const float       grab  = drag_.press_x - left;
    const auto        right = [&](std::size_t other)
    { return inner_rect().left() + column_left(other) + column_actual_width(other); };
    // It stays over the slots it may take: a frozen header in its band, a scrolling one past it.
    const float min_x = drag_.min_slot > 0 ? right(drag_.others[drag_.min_slot - 1]) : inner_rect().left();
    const float end = drag_.max_slot > 0 ? std::max(left + width, right(drag_.others[drag_.max_slot - 1])) : left + width;
    const float max_x = std::max(min_x, end - width);
    return std::clamp(drag_.pointer_x - grab, min_x, max_x);
}

float TableViewControl::header_shift(std::size_t column) const
{
    if (column >= slides_.size())
    {
        return 0.0f;
    }
    const HeaderSlide& slide = slides_[column];
    if (slide.elapsed >= 1.0)
    {
        return slide.to;
    }
    return slide.from + (slide.to - slide.from) * easing::evaluate(HeaderSlideCurve, slide.elapsed);
}

void TableViewControl::update_slides(bool instant)
{
    slides_.resize(columns_.size());
    const std::size_t slot  = drag_.dragging ? drag_slot() : drag_.own_slot;
    const float       width = drag_.dragging ? column_actual_width(drag_.column) : 0.0f;
    const bool        eases = !instant && animations_enabled() && theme_ != nullptr && theme_->animations_enabled;
    for (std::size_t c = 0; c < columns_.size(); ++c)
    {
        float target = 0.0f;
        if (drag_.dragging)
        {
            const auto it = std::ranges::find(drag_.others, c);
            if (it != drag_.others.end())
            {
                const auto k = static_cast<std::size_t>(it - drag_.others.begin());
                target = k >= slot && k < drag_.own_slot ? width : (k >= drag_.own_slot && k < slot ? -width : 0.0f);
            }
        }
        HeaderSlide& slide = slides_[c];
        if (slide.to == target)
        {
            continue;
        }
        // From where it is drawn now.
        slide = HeaderSlide{.from = header_shift(c), .to = target, .elapsed = eases ? 0.0 : 1.0};
    }
    if (eases)
    {
        request_tick();
    }
    mark_dirty(DirtyFlags::Visual);
}

void TableViewControl::cancel_column_drag()
{
    const bool was = drag_.dragging;
    drag_          = ColumnDrag{};
    slides_.clear();
    if (was)
    {
        pressed_header_ = detail::NoIndex;
        header_down_    = detail::NoIndex;
        mark_dirty(DirtyFlags::Visual);
    }
}

float TableViewControl::content_width() const
{
    return std::accumulate(actual_widths_.begin(), actual_widths_.end(), 0.0f);
}

float TableViewControl::horizontal_extent() const
{
    return std::max(0.0f, content_width() - view_width());
}

float TableViewControl::view_width() const
{
    return std::max(0.0f, inner_rect().width - list_->right_gutter());
}

Rect TableViewControl::hbar_viewport() const
{
    const Rect body = body_rect();
    return Rect{body.left(), body.top(), view_width(), body.height};
}

bool TableViewControl::hbar_shown() const
{
    return hbar_.gutter() > 0.0f ? horizontal_gutter_ > 0.0f : horizontal_extent() > 0.0f;
}

bool TableViewControl::column_frozen(std::size_t column) const
{
    // Only the leading run of frozen columns, in display order, is pinned. Hidden columns don't
    // break the run.
    const std::size_t at = column_display_index(column);
    if (at >= column_order_.size() || !columns_[column].frozen)
    {
        return false;
    }
    for (std::size_t p = 0; p < at; ++p)
    {
        const TableViewColumn& before = columns_[column_order_[p]];
        if (before.visible && !before.frozen)
        {
            return false;
        }
    }
    return true;
}

float TableViewControl::frozen_width() const
{
    float width = 0.0f;
    for (std::size_t p = 0; p < column_order_.size(); ++p)
    {
        const std::size_t c = column_order_[p];
        if (!columns_[c].visible)
        {
            continue;
        }
        if (!columns_[c].frozen || c >= actual_widths_.size())
        {
            break;
        }
        width += actual_widths_[c];
    }
    return width;
}

bool TableViewControl::column_frozen_trailing(std::size_t column) const
{
    // Only the trailing run is pinned, and a column of the leading run stays there. Hidden
    // columns don't break the run.
    if (column >= columns_.size() || !columns_[column].frozen_trailing || column_frozen(column))
    {
        return false;
    }
    for (std::size_t p = column_display_index(column); p < column_order_.size(); ++p)
    {
        const TableViewColumn& after = columns_[column_order_[p]];
        if (after.visible && !after.frozen_trailing)
        {
            return false;
        }
    }
    return true;
}

std::size_t TableViewControl::column_display_index(std::size_t column) const
{
    const auto it = std::ranges::find(column_order_, column);
    return static_cast<std::size_t>(it - column_order_.begin());
}

std::size_t TableViewControl::lead_column() const
{
    for (const std::size_t c : column_order_)
    {
        if (columns_[c].visible)
        {
            return c;
        }
    }
    return detail::NoIndex;
}

std::size_t TableViewControl::shown_column_count() const
{
    return static_cast<std::size_t>(std::ranges::count_if(columns_, [](const TableViewColumn& c) { return c.visible; }));
}

std::size_t TableViewControl::shown_column_at(std::size_t n) const
{
    for (const std::size_t c : column_order_)
    {
        if (columns_[c].visible && n-- == 0)
        {
            return c;
        }
    }
    return detail::NoIndex;
}

std::size_t TableViewControl::shown_column_number(std::size_t column) const
{
    if (column >= columns_.size() || !columns_[column].visible)
    {
        return detail::NoIndex;
    }
    std::size_t n = 0;
    for (const std::size_t c : column_order_)
    {
        if (c == column)
        {
            return n;
        }
        n += columns_[c].visible ? 1 : 0;
    }
    return detail::NoIndex;
}

float TableViewControl::trailing_frozen_width() const
{
    float width = 0.0f;
    for (std::size_t c = 0; c < columns_.size() && c < actual_widths_.size(); ++c)
    {
        if (column_frozen_trailing(c))
        {
            width += actual_widths_[c];
        }
    }
    return width;
}

Thickness TableViewControl::lead_padding(std::size_t column, Thickness padding, const Theme& theme, std::size_t row) const
{
    if (column != lead_column())
    {
        return padding;
    }
    // A tree row's first cell starts past its indent and its chevron.
    if (row != detail::NoIndex && !parent_.empty())
    {
        padding.left += tree_lead(column, row, theme);
        return padding;
    }
    // Under grouping the first column's content lines up with the group keys.
    if (!groups_.empty() && fluent_metrics(theme))
    {
        const GroupHeaderMetrics metrics = group_metrics(theme);
        padding.left                     = metrics.left + metrics.gutter + metrics.key_gap;
    }
    return padding;
}

float TableViewControl::sort_indicator_room(std::size_t column, const Theme& theme) const
{
    if (column >= columns_.size())
    {
        return 0.0f;
    }
    if (fluent_metrics(theme))
    {
        return can_user_sort_columns_ && columns_[column].can_sort ? SortIndicatorSize + SortIndicatorGap : 0.0f;
    }
    return column == sort_column_ && sort_direction_ != TableViewSortDirection::None ? SortIndicatorSize : 0.0f;
}

bool TableViewControl::trailing_line_suppressed(std::size_t column) const
{
    if (column >= actual_widths_.size())
    {
        return false;
    }
    const float right = inner_rect().left() + column_left(column) + actual_widths_[column];
    return std::abs(right - inner_rect().right()) < 0.5f;
}

float TableViewControl::scrolling_left() const
{
    return inner_rect().left() + frozen_width();
}

float TableViewControl::scrolling_right() const
{
    // Without a trailing band the scrolling columns run to the bounds, under the vertical gutter;
    // with one they stop where it is pinned.
    const float trailing = trailing_frozen_width();
    return trailing > 0.0f ? inner_rect().left() + view_width() - trailing : inner_rect().right();
}

template <typename Fn>
void TableViewControl::for_each_column_in_paint_order(Renderer& renderer, float top, float height, Fn&& draw) const
{
    // While the columns overflow, the scrolling ones are clipped to the band between the frozen
    // ones, which are then drawn over them without moving.
    const bool clip = horizontal_extent() > 0.0f;
    if (clip)
    {
        const float left = scrolling_left();
        renderer.push_clip(Rect{left, top, std::max(0.0f, scrolling_right() - left), height});
    }
    for (std::size_t c = 0; c < columns_.size(); ++c)
    {
        if (!column_pinned(c))
        {
            draw(c);
        }
    }
    if (clip)
    {
        renderer.pop_clip();
    }
    for (std::size_t c = 0; c < columns_.size(); ++c)
    {
        if (column_pinned(c))
        {
            draw(c);
        }
    }
}

float TableViewControl::column_left(std::size_t column) const
{
    if (column >= column_lefts_.size())
    {
        return 0.0f;
    }
    if (column_frozen(column))
    {
        return column_lefts_[column];
    }
    // A trailing frozen column sits where it does with the columns scrolled to their end.
    return column_lefts_[column] - (column_frozen_trailing(column) ? horizontal_extent() : horizontal_offset_);
}

Rect TableViewControl::inner_rect() const
{
    return bounds().inset(Thickness{BorderThickness});
}

Rect TableViewControl::body_rect() const
{
    return Rect{inner_rect().left(),
                inner_rect().top() + header_height_,
                inner_rect().width,
                std::max(0.0f, inner_rect().height - header_height_)};
}

float TableViewControl::natural_width(std::size_t column) const
{
    return column < natural_widths_.size() ? natural_widths_[column] : 0.0f;
}

// Fixed and Auto columns first, then the fraction columns split what is left by weight; a
// fraction column that its min or max clamps keeps that width and leaves the rest to the others.
// On an unbounded axis a fraction column sizes like Auto.
void TableViewControl::resolve_columns(float viewport_width) const
{
    const std::size_t n = columns_.size();
    // A resize's holds last while the viewport keeps its width.
    if (!star_holds_.empty() &&
        (star_holds_.size() != n || (std::isfinite(viewport_width) && std::abs(viewport_width - hold_viewport_) > 0.5f)))
    {
        star_holds_.clear();
    }
    actual_widths_.assign(n, 0.0f);
    column_lefts_.assign(n, 0.0f);
    std::vector<bool> pending(n, false);
    float             fixed = 0.0f;
    for (std::size_t c = 0; c < n; ++c)
    {
        const TableViewColumn& column = columns_[c];
        if (!column.visible)
        {
            continue; // no width, and no share of the room
        }
        switch (column.width.unit)
        {
            case GridUnit::Dip:
                actual_widths_[c] = clamp_width(column.width.value, column);
                break;
            case GridUnit::Auto:
                actual_widths_[c] = clamp_width(natural_width(c), column);
                break;
            case GridUnit::Fraction:
                if (c < star_holds_.size() && !std::isnan(star_holds_[c]))
                {
                    actual_widths_[c] = clamp_width(star_holds_[c], column);
                    break;
                }
                if (std::isfinite(viewport_width))
                {
                    pending[c] = true;
                    continue;
                }
                actual_widths_[c] = clamp_width(natural_width(c), column);
                break;
        }
        fixed += actual_widths_[c];
    }

    float remaining = std::max(0.0f, viewport_width - fixed);
    for (bool clamped = true; clamped;)
    {
        clamped      = false;
        float weight = 0.0f;
        for (std::size_t c = 0; c < n; ++c)
        {
            if (pending[c])
            {
                weight += std::max(0.0f, columns_[c].width.value);
            }
        }
        for (std::size_t c = 0; c < n && !clamped; ++c)
        {
            if (!pending[c])
            {
                continue;
            }
            const float share = weight > 0.0f ? remaining * std::max(0.0f, columns_[c].width.value) / weight : 0.0f;
            const float clamped_share = clamp_width(share, columns_[c]);
            actual_widths_[c]         = clamped_share;
            if (clamped_share != share)
            {
                // Fixed at its bound; the others share what is left.
                pending[c] = false;
                remaining  = std::max(0.0f, remaining - clamped_share);
                clamped    = true;
            }
        }
    }

    float left = 0.0f;
    for (const std::size_t c : column_order_)
    {
        column_lefts_[c] = left;
        left += actual_widths_[c];
    }
}

std::string TableViewControl::tool_tip_at(Point p) const
{
    if (cell_tool_tip_ && row_height_ > 0.0f && header_at(p) == detail::NoIndex)
    {
        const Rect body = list_->viewport_rect();
        if (body.contains(p))
        {
            const std::size_t position = list_->index_at(p.y - body.top() + list_->scroll_offset());
            const std::size_t column   = column_at(p.x);
            const std::size_t row      = row_at(position);
            if (row != detail::NoIndex && column != detail::NoIndex)
            {
                if (std::string tip = cell_tool_tip_(row, column); !tip.empty())
                {
                    return tip;
                }
            }
        }
    }
    return tool_tip();
}

std::size_t TableViewControl::header_at(Point p) const
{
    if (p.y < inner_rect().top() || p.y >= inner_rect().top() + header_height_ || p.x < inner_rect().left() ||
        p.x >= inner_rect().right())
    {
        return detail::NoIndex;
    }
    return column_at(p.x);
}

std::size_t TableViewControl::divider_at(Point p) const
{
    if (!can_user_resize_columns_ || !is_enabled())
    {
        return detail::NoIndex;
    }
    const std::size_t column = header_at(p);
    if (column == detail::NoIndex || !columns_[column].can_resize || resize_pinned(column))
    {
        return detail::NoIndex;
    }
    const float right = inner_rect().left() + column_left(column) + actual_widths_[column];
    return p.x >= right - ResizeGripperWidth ? column : detail::NoIndex;
}

std::optional<CursorShape> TableViewControl::cursor_at(Point p) const
{
    if (resizing_ != detail::NoIndex || divider_at(p) != detail::NoIndex)
    {
        return CursorShape::SizeWestEast;
    }
    return std::nullopt;
}

// ---- sorting ----

std::weak_ordering TableViewControl::compare_text(const std::string& a, const std::string& b)
{
    const std::optional<double> na = as_number(a);
    const std::optional<double> nb = as_number(b);
    if (na && nb)
    {
        return *na < *nb   ? std::weak_ordering::less
               : *nb < *na ? std::weak_ordering::greater
                           : std::weak_ordering::equivalent;
    }
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i)
    {
        const char ca = fold(a[i]);
        const char cb = fold(b[i]);
        if (ca != cb)
        {
            return static_cast<unsigned char>(ca) < static_cast<unsigned char>(cb)
                       ? std::weak_ordering::less
                       : std::weak_ordering::greater;
        }
    }
    if (a.size() != b.size())
    {
        return a.size() < b.size() ? std::weak_ordering::less : std::weak_ordering::greater;
    }
    return a <=> b; // "abc" before "ABC" only when nothing else tells them apart
}

// Builds the view: the rows in sort order and, while grouped, filed under a header row per group,
// the groups in the order their keys first appear and a collapsed group's rows left out.
void TableViewControl::apply_sort()
{
    std::vector<std::size_t> sorted(rows_.size());
    std::iota(sorted.begin(), sorted.end(), std::size_t{0});
    if (sort_column_ != detail::NoIndex && sort_direction_ != TableViewSortDirection::None &&
        sort_column_ < columns_.size())
    {
        const std::size_t column     = sort_column_;
        const bool        descending = sort_direction_ == TableViewSortDirection::Descending;
        const auto        cell       = [&](std::size_t row) -> const std::string& { return cell_text(row, column); };
        // Stable both ways, so rows that compare equal keep their source order.
        std::ranges::stable_sort(sorted,
                                 [&](std::size_t a, std::size_t b)
                                 {
                                     const std::weak_ordering o = sort_comparer_ ? sort_comparer_(column, a, b)
                                                                                 : compare_text(cell(a), cell(b));
                                     return descending ? o > 0 : o < 0;
                                 });
    }

    const std::size_t n = rows_.size();
    if (passes_.size() != n)
    {
        run_filter();
    }
    const bool filtered = filter_enabled_ && row_filter_;

    // The tree: each row's parent, with a chain that loops back cut at the row, and its depth.
    parent_.clear();
    depth_.assign(n, 0);
    has_children_.assign(n, 0);
    context_.assign(n, 0);
    if (hierarchy_enabled_ && !row_keys_.empty() && n > 0)
    {
        std::unordered_map<std::string_view, std::size_t> by_key;
        for (std::size_t r = 0; r < n && r < row_keys_.size(); ++r)
        {
            if (!row_keys_[r].empty())
            {
                by_key.try_emplace(row_keys_[r], r);
            }
        }
        parent_.assign(n, detail::NoIndex);
        for (std::size_t r = 0; r < n && r < parent_keys_.size(); ++r)
        {
            if (const auto it = by_key.find(parent_keys_[r]);
                !parent_keys_[r].empty() && it != by_key.end() && it->second != r)
            {
                parent_[r] = it->second;
            }
        }
        std::vector<std::size_t> seen(n, detail::NoIndex);
        for (std::size_t r = 0; r < n; ++r)
        {
            for (std::size_t up = parent_[r]; up != detail::NoIndex && seen[up] != r; up = parent_[up])
            {
                if (up == r)
                {
                    parent_[r] = detail::NoIndex; // the chain came back: a top-level row
                    break;
                }
                seen[up] = r;
            }
        }
        for (std::size_t r = 0; r < n; ++r)
        {
            for (std::size_t up = parent_[r]; up != detail::NoIndex; up = parent_[up])
            {
                ++depth_[r];
            }
        }
    }
    const bool tree = !parent_.empty();

    // What the filter shows: the passing rows and, in a tree, the rows above them.
    kept_.assign(n, filtered ? 0 : 1);
    if (filtered)
    {
        for (std::size_t r = 0; r < n; ++r)
        {
            if (passes_[r] == 0)
            {
                continue;
            }
            kept_[r] = 1;
            for (std::size_t up = tree ? parent_[r] : detail::NoIndex;
                 up != detail::NoIndex && context_[up] == 0 && passes_[up] == 0;
                 up = parent_[up])
            {
                kept_[up]    = 1;
                context_[up] = 1;
            }
        }
    }
    kept_count_ = static_cast<std::size_t>(std::ranges::count(kept_, 1));

    // Each shown row's children in sort order, then the shown order: a row, then while it is
    // expanded the rows under it.
    std::vector<std::size_t>              tops;
    std::vector<std::vector<std::size_t>> children(tree ? n : 0);
    for (const std::size_t r : sorted)
    {
        if (kept_[r] == 0)
        {
            continue;
        }
        if (tree && parent_[r] != detail::NoIndex)
        {
            children[parent_[r]].push_back(r);
            has_children_[parent_[r]] = 1;
        }
        else
        {
            tops.push_back(r);
        }
    }
    const auto unfold = [&](std::size_t top, std::vector<std::size_t>& out)
    {
        std::vector<std::size_t> stack{top};
        while (!stack.empty())
        {
            const std::size_t r = stack.back();
            stack.pop_back();
            out.push_back(r);
            if (tree && has_children_[r] != 0 && row_expanded(r))
            {
                stack.insert(stack.end(), children[r].rbegin(), children[r].rend());
            }
        }
    };

    retire_group_headers(); // built for the groups that are about to go
    groups_.clear();
    row_group_.clear();
    position_group_.clear();
    if (!grouping_enabled_ || group_keys_.empty() || kept_count_ == 0)
    {
        order_.clear();
        order_.reserve(kept_count_);
        for (const std::size_t top : tops)
        {
            unfold(top, order_);
        }
    }
    else
    {
        // The top-level rows are filed by their keys, and the rows under them follow.
        std::unordered_map<std::string, std::size_t> index;
        row_group_.assign(n, detail::NoIndex);
        for (std::size_t r = 0; r < n; ++r)
        {
            if (kept_[r] == 0 || (tree && parent_[r] != detail::NoIndex))
            {
                continue;
            }
            const std::string& key = r < group_keys_.size() ? group_keys_[r] : EmptyText;
            const auto [it, added] = index.try_emplace(key, groups_.size());
            if (added)
            {
                groups_.push_back(Group{.key = key, .expanded = std::ranges::find(collapsed_, key) == collapsed_.end()});
            }
            row_group_[r] = it->second;
        }
        for (std::size_t r = 0; r < n; ++r)
        {
            std::size_t top = r;
            while (tree && parent_[top] != detail::NoIndex)
            {
                top = parent_[top];
            }
            if (kept_[r] != 0)
            {
                row_group_[r] = row_group_[top];
                ++groups_[row_group_[r]].count;
            }
        }
        std::vector<std::vector<std::size_t>> members(groups_.size());
        for (const std::size_t top : tops)
        {
            unfold(top, members[row_group_[top]]);
        }
        order_.clear();
        order_.reserve(kept_count_ + groups_.size());
        for (std::size_t g = 0; g < groups_.size(); ++g)
        {
            groups_[g].header = order_.size();
            order_.push_back(detail::NoIndex);
            position_group_.push_back(g);
            if (groups_[g].expanded)
            {
                for (const std::size_t r : members[g])
                {
                    order_.push_back(r);
                    position_group_.push_back(g);
                }
            }
        }
    }
    positions_.assign(rows_.size(), detail::NoIndex);
    for (std::size_t position = 0; position < order_.size(); ++position)
    {
        if (order_[position] != detail::NoIndex)
        {
            positions_[order_[position]] = position;
        }
    }
    if (cursor_header_ >= groups_.size())
    {
        cursor_header_ = detail::NoIndex;
    }
}

// ---- filtering ----

void TableViewControl::run_filter()
{
    passes_.assign(rows_.size(), 1);
    if (filter_enabled_ && row_filter_)
    {
        for (std::size_t r = 0; r < rows_.size(); ++r)
        {
            passes_[r] = row_filter_(r) ? 1 : 0;
        }
    }
}

void TableViewControl::drop_hidden_selection()
{
    if (cursor_ != detail::NoIndex && !row_shown_by_filter(cursor_))
    {
        cursor_ = detail::NoIndex;
    }
    if (anchor_ != detail::NoIndex && !row_shown_by_filter(anchor_))
    {
        anchor_ = detail::NoIndex;
    }
    std::vector<std::size_t> rows = selection_;
    std::erase_if(rows, [this](std::size_t row) { return !row_shown_by_filter(row); });
    replace_selection(std::move(rows));
}

void TableViewControl::set_row_filter(RowFilter filter)
{
    if (editor_ != nullptr && !commit_edit())
    {
        (void)cancel_edit();
    }
    row_filter_ = std::move(filter);
    refresh_filter();
}

void TableViewControl::refresh_filter()
{
    if (editor_ != nullptr && !commit_edit())
    {
        (void)cancel_edit();
    }
    context_collapsed_.clear(); // the rows a new filter keeps for context show expanded
    run_filter();
    reshape_rows();
    drop_hidden_selection();
}

void TableViewControl::set_filter_enabled(bool enabled)
{
    if (filter_enabled_ == enabled)
    {
        return;
    }
    filter_enabled_ = enabled;
    refresh_filter();
}

// ---- tree ----

void TableViewControl::set_row_parents(std::vector<std::string> keys, std::vector<std::string> parent_keys)
{
    store_row_parents(std::move(keys), std::move(parent_keys));
    reshape_rows();
    close_hidden_edit();     // a row moved under a collapsed parent
    drop_hidden_selection(); // a parent shown only for a row under it may be gone
}

void TableViewControl::store_row_parents(std::vector<std::string> keys, std::vector<std::string> parent_keys)
{
    row_keys_    = std::move(keys);
    parent_keys_ = std::move(parent_keys);
    // The expansion of a key no row has any more is forgotten.
    const std::unordered_set<std::string> used(row_keys_.begin(), row_keys_.end());
    std::erase_if(expansion_flips_, [&](const std::string& key) { return !used.contains(key); });
    std::erase_if(context_collapsed_, [&](const std::string& key) { return !used.contains(key); });
    cursor_header_ = detail::NoIndex;
}

void TableViewControl::set_hierarchy_enabled(bool enabled)
{
    if (hierarchy_enabled_ == enabled)
    {
        return;
    }
    hierarchy_enabled_ = enabled;
    cursor_header_     = detail::NoIndex;
    reshape_rows();
    close_hidden_edit();     // a nested row under a collapsed parent
    drop_hidden_selection(); // flat rows show no parent for the rows the filter passes
}

bool TableViewControl::row_expanded(std::size_t row) const
{
    const std::string& key = row < row_keys_.size() ? row_keys_[row] : EmptyText;
    if (row < context_.size() && context_[row] != 0)
    {
        return !context_collapsed_.contains(key);
    }
    return rows_expanded_default_ != expansion_flips_.contains(key);
}

bool TableViewControl::is_row_expanded(std::size_t row) const
{
    return row_has_children(row) && row_expanded(row);
}

void TableViewControl::set_row_expanded(std::size_t row, bool expanded)
{
    if (!row_has_children(row) || row_expanded(row) == expanded)
    {
        return;
    }
    const std::string& key = row_keys_[row];
    if (context_[row] != 0)
    {
        if (expanded)
        {
            context_collapsed_.erase(key);
        }
        else
        {
            context_collapsed_.insert(key);
        }
    }
    else if (expanded != rows_expanded_default_)
    {
        expansion_flips_.insert(key);
    }
    else
    {
        expansion_flips_.erase(key);
    }
    if (!expanded)
    {
        const auto under = [this, row](std::size_t r)
        {
            for (std::size_t up = r < parent_.size() ? parent_[r] : detail::NoIndex; up != detail::NoIndex;
                 up             = parent_[up])
            {
                if (up == row)
                {
                    return true;
                }
            }
            return false;
        };
        // An edit over a row about to be hidden closes first, and a cursor there moves up to `row`.
        if (editor_ != nullptr && under(edit_row_) && !commit_edit())
        {
            (void)cancel_edit();
        }
        if (cursor_ != detail::NoIndex && under(cursor_))
        {
            cursor_ = row;
        }
    }
    reshape_rows();
}

void TableViewControl::toggle_row(std::size_t row)
{
    set_row_expanded(row, !is_row_expanded(row));
}

void TableViewControl::expand_row_subtree(std::size_t row)
{
    if (!row_has_children(row))
    {
        return;
    }
    for (std::size_t r = 0; r < rows_.size(); ++r)
    {
        bool under = r == row;
        for (std::size_t up = parent_[r]; up != detail::NoIndex && !under; up = parent_[up])
        {
            under = up == row;
        }
        if (!under || has_children_[r] == 0)
        {
            continue;
        }
        if (context_[r] != 0)
        {
            context_collapsed_.erase(row_keys_[r]);
        }
        else if (rows_expanded_default_)
        {
            expansion_flips_.erase(row_keys_[r]);
        }
        else
        {
            expansion_flips_.insert(row_keys_[r]);
        }
    }
    reshape_rows();
}

void TableViewControl::expand_all_rows()
{
    rows_expanded_default_ = true;
    expansion_flips_.clear();
    context_collapsed_.clear();
    reshape_rows();
}

void TableViewControl::collapse_all_rows()
{
    if (editor_ != nullptr && row_depth(edit_row_) > 0 && !commit_edit())
    {
        (void)cancel_edit();
    }
    rows_expanded_default_ = false;
    expansion_flips_.clear();
    context_collapsed_.clear();
    for (std::size_t r = 0; r < context_.size() && r < row_keys_.size(); ++r)
    {
        if (context_[r] != 0)
        {
            context_collapsed_.insert(row_keys_[r]);
        }
    }
    reshape_rows();
}

void TableViewControl::reshape_rows()
{
    apply_sort();
    lift_cursor_out_of_collapse();
    refresh_rows();
}

void TableViewControl::close_hidden_edit()
{
    // While on_cell_edited_ decides a commit (the rows changed from inside it), that commit closes it.
    if (editor_ != nullptr && !committing_ && row_position(edit_row_) == detail::NoIndex && !commit_edit())
    {
        (void)cancel_edit();
    }
}

void TableViewControl::lift_cursor_out_of_collapse()
{
    // A cursor on a row a collapse hid moves to the nearest row above it that shows.
    if (!parent_.empty() && cursor_ < positions_.size() && positions_[cursor_] == detail::NoIndex)
    {
        std::size_t up = parent_[cursor_];
        while (up != detail::NoIndex && positions_[up] == detail::NoIndex)
        {
            up = parent_[up];
        }
        if (up != detail::NoIndex)
        {
            cursor_ = up;
        }
    }
}

float TableViewControl::tree_indent(std::size_t row, const Theme& theme) const
{
    // Under grouping the top-level chevrons line up with the group keys.
    const GroupHeaderMetrics metrics = group_metrics(theme);
    const float              base    = groups_.empty() ? 0.0f : metrics.left + metrics.gutter + metrics.key_gap;
    return base + static_cast<float>(row_depth(row)) * TreeIndentStep;
}

float TableViewControl::tree_lead(std::size_t column, std::size_t row, const Theme& theme) const
{
    if (parent_.empty() || row == detail::NoIndex || column != lead_column())
    {
        return 0.0f;
    }
    return tree_indent(row, theme) + TreeExpanderSize;
}

Rect TableViewControl::tree_gutter(std::size_t row, const Rect& row_rect, const Theme& theme) const
{
    const std::size_t lead = lead_column();
    if (parent_.empty() || lead == detail::NoIndex || row >= rows_.size())
    {
        return Rect{};
    }
    return Rect{row_rect.left() + column_left(lead) + tree_indent(row, theme),
                row_rect.top(),
                TreeExpanderSize,
                row_rect.height};
}

bool TableViewControl::sort_by_column(std::size_t column, TableViewSortDirection direction)
{
    if (column >= columns_.size())
    {
        return false;
    }
    if (direction == TableViewSortDirection::None)
    {
        if (sort_column_ == detail::NoIndex)
        {
            return false;
        }
        sort_column_    = detail::NoIndex;
        sort_direction_ = TableViewSortDirection::None;
    }
    else
    {
        if (column == sort_column_ && direction == sort_direction_)
        {
            return false;
        }
        sort_column_    = column;
        sort_direction_ = direction;
    }
    apply_sort();
    refresh_rows();
    update_ghost(true);
    if (on_sorted_)
    {
        on_sorted_(TableViewSortedArgs{.column = detail::optional_index(sort_column_), .direction = sort_direction_});
    }
    return true;
}

bool TableViewControl::toggle_sort_direction(std::size_t column)
{
    if (column >= columns_.size())
    {
        return false;
    }
    const TableViewSortCycle     cycle            = columns_[column].sort_cycle;
    const bool                   opens_descending = cycle == TableViewSortCycle::DescendingAscending ||
                                                    cycle == TableViewSortCycle::DescendingAscendingNone;
    const bool                   ends_unsorted    = cycle == TableViewSortCycle::AscendingDescendingNone ||
                                                    cycle == TableViewSortCycle::DescendingAscendingNone;
    const TableViewSortDirection opening          = opens_descending ? TableViewSortDirection::Descending
                                                                     : TableViewSortDirection::Ascending;
    const TableViewSortDirection second           = opens_descending ? TableViewSortDirection::Ascending
                                                                     : TableViewSortDirection::Descending;
    const TableViewSortDirection current = column == sort_column_ ? sort_direction_ : TableViewSortDirection::None;

    TableViewSortDirection next = opening;
    if (current == opening)
    {
        next = second;
    }
    else if (current == second)
    {
        next = ends_unsorted ? TableViewSortDirection::None : opening;
    }
    if (on_sorting_)
    {
        TableViewSortingArgs args{.column = column, .direction = next};
        bool                 canceled = false;
        canceled                      = detail::canceled(on_sorting_(args));
        if (canceled)
        {
            return false;
        }
    }
    return sort_by_column(column, next);
}

void TableViewControl::set_can_user_sort_columns(bool can)
{
    can_user_sort_columns_ = can;
    pressed_header_        = detail::NoIndex;
    mark_dirty(DirtyFlags::Visual);
}

// ---- selection ----

bool TableViewControl::is_row_selected(std::size_t row) const
{
    return std::ranges::binary_search(selection_, row);
}

float TableViewControl::selection_opacity(std::size_t row) const
{
    return std::ranges::binary_search(fading_rows_, row) ? selection_fade_ : 1.0f;
}

void TableViewControl::replace_selection(std::vector<std::size_t> rows)
{
    // A row the filter hides is never selected.
    std::erase_if(rows, [this](std::size_t row) { return !row_shown_by_filter(row); });
    std::ranges::sort(rows);
    rows.erase(std::ranges::unique(rows).begin(), rows.end());
    if (selection_mode_ == SelectionMode::None)
    {
        rows.clear();
    }
    else if (selection_mode_ == SelectionMode::Single && rows.size() > 1)
    {
        rows.resize(1);
    }
    if (rows == selection_)
    {
        return;
    }
    // The newly selected rows fade their ring in.
    fading_rows_.clear();
    std::ranges::set_difference(rows, selection_, std::back_inserter(fading_rows_));
    selection_fade_ = 1.0f;
    if (!fading_rows_.empty() && animations_enabled() && (theme_ == nullptr || theme_->animations_enabled))
    {
        selection_fade_ = 0.0f;
        request_tick();
    }
    selection_ = std::move(rows);
    mark_dirty(DirtyFlags::Visual);
    if (on_selection_changed_)
    {
        on_selection_changed_(selected_row());
    }
}

void TableViewControl::select_row(std::size_t index)
{
    if (rows_.empty() || selection_mode_ == SelectionMode::None)
    {
        return;
    }
    if (index == detail::NoIndex)
    {
        replace_selection({}); // None names no row; it is not "the last one"
        return;
    }
    index = std::min(index, rows_.size() - 1);
    if (!row_shown_by_filter(index))
    {
        replace_selection({}); // a row the filter hides is never selected
        return;
    }
    // Cursor and scroll first: the selection handler may replace the rows.
    cursor_ = anchor_ = index;
    cursor_header_    = detail::NoIndex;
    scroll_into_view(positions_[index]);
    replace_selection({index});
}

void TableViewControl::set_selected_rows(std::vector<std::size_t> rows)
{
    replace_selection(std::move(rows));
    if (!selection_.empty())
    {
        cursor_ = anchor_ = selection_.front();
    }
}

void TableViewControl::set_selection_mode(SelectionMode mode)
{
    if (mode == selection_mode_)
    {
        return;
    }
    selection_mode_ = mode;
    switch (mode)
    {
        case SelectionMode::None:
            replace_selection({});
            break;
        case SelectionMode::Single:
            if (selection_.size() > 1)
            {
                replace_selection({selection_.front()});
            }
            break;
        case SelectionMode::Multiple:
        case SelectionMode::Extended:
            break;
    }
    mark_dirty(DirtyFlags::Visual);
}

std::size_t TableViewControl::first_row_position() const
{
    for (std::size_t position = 0; position < order_.size(); ++position)
    {
        if (order_[position] != detail::NoIndex)
        {
            return position;
        }
    }
    return detail::NoIndex;
}

// Every row between two view positions; the group headers in between are skipped.
void TableViewControl::select_range(std::size_t from_position, std::size_t to_position, bool clear_first)
{
    const std::size_t        lo   = std::min(from_position, to_position);
    const std::size_t        hi   = std::min(std::max(from_position, to_position), order_.size() - 1);
    std::vector<std::size_t> rows = clear_first ? std::vector<std::size_t>{} : selection_;
    for (std::size_t p = lo; p <= hi; ++p)
    {
        if (order_[p] != detail::NoIndex)
        {
            rows.push_back(order_[p]);
        }
    }
    replace_selection(std::move(rows));
}

void TableViewControl::row_clicked(std::size_t position, bool shift, bool ctrl)
{
    if (!is_enabled() || position >= order_.size() || order_[position] == detail::NoIndex)
    {
        return;
    }
    const std::size_t row = order_[position];
    cursor_               = row;
    cursor_header_        = detail::NoIndex;
    mark_dirty(DirtyFlags::Visual);
    // An anchor in a collapsed group has no position; the click starts over from its own row.
    if (anchor_ == detail::NoIndex || row_position(anchor_) == detail::NoIndex)
    {
        anchor_ = row;
    }
    switch (selection_mode_)
    {
        case SelectionMode::None:
            return;
        case SelectionMode::Single:
            anchor_ = row; // before the event: its handler may replace the rows
            replace_selection({row});
            return;
        case SelectionMode::Multiple:
            if (shift)
            {
                // The range takes the anchor's state, as a list's Multiple mode does.
                const bool select = is_row_selected(anchor_);
                if (select)
                {
                    select_range(positions_[anchor_], position, false);
                }
                else
                {
                    const std::size_t        lo = std::min(positions_[anchor_], position);
                    const std::size_t        hi = std::max(positions_[anchor_], position);
                    std::vector<std::size_t> rows;
                    for (const std::size_t r : selection_)
                    {
                        if (positions_[r] == detail::NoIndex || positions_[r] < lo || positions_[r] > hi)
                        {
                            rows.push_back(r);
                        }
                    }
                    replace_selection(std::move(rows));
                }
                return;
            }
            [[fallthrough]];
        case SelectionMode::Extended:
            if (selection_mode_ == SelectionMode::Extended && shift)
            {
                select_range(positions_[anchor_], position, !ctrl);
                return;
            }
            anchor_ = row; // before the event: its handler may replace the rows
            if (selection_mode_ == SelectionMode::Multiple || ctrl)
            {
                std::vector<std::size_t> rows = selection_;
                if (is_row_selected(row))
                {
                    std::erase(rows, row);
                }
                else
                {
                    rows.push_back(row);
                }
                replace_selection(std::move(rows));
            }
            else
            {
                replace_selection({row});
            }
            return;
    }
}

void TableViewControl::cursor_moved(std::size_t position, bool shift, bool ctrl)
{
    const std::size_t row = order_[position];
    cursor_               = row;
    mark_dirty(DirtyFlags::Visual);
    scroll_into_view(position); // first: the selection handler below may replace the rows
    if (anchor_ != detail::NoIndex && row_position(anchor_) == detail::NoIndex)
    {
        anchor_ = detail::NoIndex; // hidden in a collapsed group
    }
    switch (selection_mode_)
    {
        case SelectionMode::None:
            break;
        case SelectionMode::Single:
            anchor_ = row; // before the event: its handler may replace the rows
            replace_selection({row});
            break;
        case SelectionMode::Multiple:
            if (shift && anchor_ != detail::NoIndex)
            {
                select_range(positions_[anchor_], position, false);
            }
            else if (!shift)
            {
                anchor_ = row;
            }
            break;
        case SelectionMode::Extended:
            if (shift)
            {
                if (anchor_ == detail::NoIndex)
                {
                    anchor_ = row;
                }
                select_range(positions_[anchor_], position, !ctrl);
            }
            else if (!ctrl)
            {
                anchor_ = row; // before the event: its handler may replace the rows
                replace_selection({row});
            }
            break;
    }
}

// A group header takes the cursor but never the selection.
void TableViewControl::move_cursor(std::size_t position, bool shift, bool ctrl)
{
    if (is_group_header(position))
    {
        cursor_header_ = position_group(position);
        mark_dirty(DirtyFlags::Visual);
        scroll_into_view(position);
        return;
    }
    cursor_header_ = detail::NoIndex;
    cursor_moved(position, shift, ctrl);
}

std::size_t TableViewControl::cursor_position() const
{
    if (cursor_header_ != detail::NoIndex)
    {
        return cursor_header_ < groups_.size() ? groups_[cursor_header_].header : detail::NoIndex;
    }
    const std::size_t keyed = selection_mode_ == SelectionMode::Single && first_selected_row() != detail::NoIndex
                                  ? first_selected_row()
                                  : cursor_;
    // A selected row a collapse hid leaves the keyboard where the collapse put it.
    const std::size_t position = row_position(keyed);
    return position != detail::NoIndex ? position : row_position(cursor_);
}

bool TableViewControl::position_in_view(std::size_t position) const
{
    if (position == detail::NoIndex || position >= order_.size() || row_height_ <= 0.0f)
    {
        return false;
    }
    const float top    = list_->item_top(position);
    const float offset = list_->scroll_offset();
    return top + list_->item_extent(position) > offset && top < offset + list_->bounds().height;
}

void TableViewControl::scroll_into_view(std::size_t position)
{
    if (position == detail::NoIndex || row_height_ <= 0.0f)
    {
        return;
    }
    const float item_top        = list_->item_top(position);
    const float item_bottom     = item_top + list_->item_extent(position);
    const float viewport_height = list_->bounds().height;

    float offset = list_->scroll_offset();
    if (item_top < offset)
    {
        offset = item_top;
    }
    else if (item_bottom > offset + viewport_height)
    {
        offset = item_bottom - viewport_height;
    }
    if (offset != list_->scroll_offset())
    {
        list_->set_scroll_offset(offset);
        after_vertical_scroll();
    }
}

// Auto columns size to the cells in view, so rows scrolled in may widen them; template cells that
// left the view go.
void TableViewControl::after_vertical_scroll()
{
    update_sticky_header();
    prune_cells();
    if (std::ranges::any_of(columns_, [](const TableViewColumn& c) { return c.width.unit == GridUnit::Auto; }))
    {
        mark_dirty(DirtyFlags::Layout);
    }
}

// ---- appearance ----

bool TableViewControl::wants_horizontal_lines() const
{
    return grid_lines_ == TableViewGridLinesVisibility::All || grid_lines_ == TableViewGridLinesVisibility::Horizontal;
}

bool TableViewControl::wants_vertical_lines() const
{
    return grid_lines_ == TableViewGridLinesVisibility::All || grid_lines_ == TableViewGridLinesVisibility::Vertical;
}

void TableViewControl::set_grid_lines_visibility(TableViewGridLinesVisibility lines)
{
    grid_lines_ = lines;
    mark_dirty(DirtyFlags::Visual);
}

void TableViewControl::set_alternating_rows(bool on)
{
    alternating_rows_ = on;
    mark_dirty(DirtyFlags::Visual);
}

void TableViewControl::set_alternating_row_background(Paint paint)
{
    alternating_background_ = std::move(paint);
    mark_dirty(DirtyFlags::Visual);
}

// ---- layout ----

Size TableViewControl::measure_override(Size outer, const MeasureContext& context) const
{
    // The outer border takes its thickness off every side.
    const Size available{std::max(0.0f, outer.width - 2.0f * BorderThickness),
                         std::max(0.0f, outer.height - 2.0f * BorderThickness)};
    measurer_ = &context.measurer;
    theme_    = &context.theme;

    // Content widths for Auto and star columns: the header and the cells of the rows in view,
    // template cells at their own desired width.
    const float body_height = std::max(0.0f, available.height - header_height_);
    std::size_t first       = 0;
    std::size_t last        = order_.size();
    if (std::isfinite(body_height) && row_height_ > 0.0f)
    {
        first = std::min(order_.size(), list_->index_at(list_->scroll_offset()));
        last  = std::min(order_.size(), list_->index_at(list_->scroll_offset() + body_height) + 1);
    }
    natural_widths_.assign(columns_.size(), 0.0f);
    for (std::size_t c = 0; c < columns_.size(); ++c)
    {
        if (columns_[c].width.unit == GridUnit::Dip || !columns_[c].visible)
        {
            continue;
        }
        natural_widths_[c] = content_width_of(c, first, last, context);
    }

    resolve_columns(Unbounded);
    const float total_column_width = content_width();

    // An era's horizontal bar takes a gutter below the rows while the columns overflow what the
    // vertical one leaves them, and the rows are measured again above it.
    hbar_.apply_theme(context.theme);
    horizontal_gutter_       = 0.0f;
    const float width        = std::isfinite(available.width) ? available.width : total_column_width;
    Size        body_desired = list_->measure({width, body_height}, context);
    if (const float gutter = hbar_.gutter();
        gutter > 0.0f && std::isfinite(available.width) && total_column_width > available.width - list_->right_gutter())
    {
        horizontal_gutter_ = gutter;
        body_desired       = list_->measure({width, std::max(0.0f, body_height - gutter)}, context);
        body_desired.height += gutter;
    }
    const Size body_available{width, body_height};
    if (empty_content_ && kept_count_ == 0)
    {
        const Size empty    = empty_content_->measure(body_available, context);
        empty_desired_      = empty;
        body_desired.width  = std::max(body_desired.width, empty.width);
        body_desired.height = std::max(body_desired.height, empty.height);
    }

    Size desired{std::max(total_column_width, body_desired.width), header_height_ + body_desired.height};
    desired.width  = std::min(desired.width, available.width) + 2.0f * BorderThickness;
    desired.height = std::min(desired.height, available.height) + 2.0f * BorderThickness;
    return desired;
}

void TableViewControl::arrange_override(const Rect& outer, const ArrangeContext&)
{
    const Rect final_rect = outer.inset(Thickness{BorderThickness});
    // Retired, so the layout pass and the tab ring and popups Window refreshes after it are done with them
    for (std::unique_ptr<Element>& element : retired_)
    {
        detail::retire(std::move(element));
    }
    retired_.clear();
    const float columns_room = std::max(0.0f, final_rect.width - list_->right_gutter());
    resolve_columns(columns_room);
    horizontal_offset_ = std::clamp(horizontal_offset_, 0.0f, std::max(0.0f, content_width() - columns_room));

    // The captions, trimmed to the widths just resolved (less the chevron's box on the sorted one).
    header_text_.clear();
    header_text_.reserve(columns_.size());
    for (std::size_t c = 0; c < columns_.size(); ++c)
    {
        if (measurer_ == nullptr || theme_ == nullptr)
        {
            header_text_.push_back(columns_[c].header);
            continue;
        }
        const float room = std::max(0.0f,
                                    actual_widths_[c] - cell_padding(*theme_, row_height_).horizontal() -
                                        sort_indicator_room(c, *theme_));
        header_text_.push_back(trim_to_width(columns_[c].header, header_text_style(*theme_), room, *measurer_));
    }

    const Rect body{final_rect.left(),
                    final_rect.top() + header_height_,
                    final_rect.width,
                    std::max(0.0f, final_rect.height - header_height_)};
    list_->arrange(Rect{body.left(), body.top(), body.width, std::max(0.0f, body.height - horizontal_gutter_)});
    update_sticky_header();
    prune_cells();
    if (header_automation_)
    {
        header_automation_->sync();
    }

    if (empty_content_ && kept_count_ == 0)
    {
        // The empty content is centered in the body.
        const Size desired = empty_desired_;
        const Size size{std::min(desired.width, body.width), std::min(desired.height, body.height)};
        empty_content_->arrange(Rect{body.left() + (body.width - size.width) * 0.5f,
                                     body.top() + (body.height - size.height) * 0.5f,
                                     size.width,
                                     size.height});
    }
}

// ---- render ----

void TableViewControl::render_override(Renderer& renderer, const RenderContext& context) const
{
    const Theme& theme = context.theme;
    const Rect   header_rect{inner_rect().left(), inner_rect().top(), inner_rect().width, header_height_};
    // The tabular header colors only with the subtle-selection package (Theme::fluent()): `palette` is
    // not populated for the era themes, so their header keeps the menu surface.
    const bool  subtle    = detail::controls(theme).list_item_subtle_selection;
    const bool  contrast  = fluent_contrast(theme);
    const Color header_bg = subtle ? theme.palette.tabular_header_background : theme.surfaces.menu;
    // The sort chevron of the era packs is in their menu text color.
    const Color chevron = !is_enabled() ? theme.colors().text_disabled
                          : subtle      ? theme.palette.text_fill_secondary
                                        : theme.surfaces.menu_text;
    // The strip follows the border's rounded top corners: a rounded band clipped to its top half,
    // then the rest square, so a translucent fill never covers a pixel twice.
    const float inner_radius = std::min(std::max(0.0f, theme.corner_radius - BorderThickness), header_rect.height * 0.5f);
    if (header_bg.a > 0.0f)
    {
        fill_top_corners(renderer, header_rect, inner_radius, true, true, header_bg);
    }

    const Thickness padding    = cell_padding(theme, row_height_);
    const TextStyle style      = header_text_style(theme);
    const Color     line_color = grid_line_color(theme);
    // `lifted`: the header a drag is moving, drawn over the others at `left`, pressed.
    const auto draw_header_at = [&](std::size_t c, float left, bool lifted)
    {
        const float width = actual_widths_[c];
        const Rect  cell{left, header_rect.top(), width, header_rect.height};
        const bool  sortable = (can_user_sort_columns_ && columns_[c].can_sort) || lifted;
        const bool  pressed  = is_enabled() && (pressed_header_ == c || lifted);
        const bool  hot      = is_enabled() && (pressed || hovered_header_ == c);
        const bool  trailing = !lifted && trailing_line_suppressed(c);
        const bool  leading  = !lifted && std::abs(left - inner_rect().left()) < 0.5f;
        if (lifted && !subtle && !contrast)
        {
            // The era packs' header face, pressed. The Fluent look keeps its press fill alone.
            renderer.fill_rounded_rect(cell, 0.0f, theme.surfaces.menu);
            renderer.fill_rounded_rect(cell, 0.0f, theme.colors().control_fill_hover.with_alpha(TableViewHoverOverlayAlpha));
        }
        // A sortable header shows its press. Under high contrast it is a button face that turns
        // Highlight under the pointer.
        if (subtle && sortable && pressed)
        {
            fill_top_corners(renderer, cell, inner_radius, leading, trailing, theme.palette.subtle_fill_tertiary);
        }
        else if (contrast && sortable)
        {
            fill_top_corners(renderer,
                             cell,
                             inner_radius,
                             leading,
                             trailing,
                             hot ? theme.colors().selection : theme.button_normal.background);
        }
        const Color text = !is_enabled()                 ? theme.colors().text_disabled
                           : subtle                      ? theme.palette.text_fill_secondary
                           : contrast && sortable && hot ? theme.colors().selection_text
                           : contrast && sortable        ? theme.button_normal.text
                                                         : theme.surfaces.menu_text;

        const bool sorted  = c == sort_column_ && sort_direction_ != TableViewSortDirection::None;
        Rect       caption = text_rect(cell, padding, theme, false);
        caption.width      = std::max(0.0f, caption.width - sort_indicator_room(c, theme));
        // The trimmed caption from arrange(); the raw one before the first arrange.
        renderer.draw_text(c < header_text_.size() ? header_text_[c] : columns_[c].header, caption, text, style);
        if (!sorted && c == ghost_column_ && fluent_metrics(theme))
        {
            // An unsorted sortable header under the pointer or the keyboard shows where a click
            // would take it.
            const Rect box{cell.right() - padding.right - SortIndicatorSize,
                           header_rect.top() + (header_rect.height - SortIndicatorSize) * 0.5f,
                           SortIndicatorSize,
                           SortIndicatorSize};
            draw_sort_arrow(renderer, box, false, text.with_alpha(text.a * ghost_fade_));
        }
        if (sorted && fluent_metrics(theme))
        {
            // The arrow in the header's text color, at the trailing end of the padded content.
            const Rect box{cell.right() - padding.right - SortIndicatorSize,
                           header_rect.top() + (header_rect.height - SortIndicatorSize) * 0.5f,
                           SortIndicatorSize,
                           SortIndicatorSize};
            draw_sort_arrow(renderer, box, sort_direction_ == TableViewSortDirection::Descending, text);
        }
        else if (sorted)
        {
            // The chevron sits on the header's trailing edge, in its own box.
            const Rect box{left + width - SortIndicatorSize,
                           header_rect.top() + (header_rect.height - SortIndicatorSize) * 0.5f,
                           SortIndicatorSize,
                           SortIndicatorSize};
            draw_icon(renderer,
                      sort_direction_ == TableViewSortDirection::Ascending ? SortAscendingGlyph : SortDescendingGlyph,
                      box,
                      chevron,
                      SortIndicatorGlyphSize,
                      theme.icon_font_family);
        }
        // The header separators show whatever the grid lines are, except where the border is. A
        // lifted header has one on each side.
        if (!trailing)
        {
            renderer.stroke_line(Point{left + width, header_rect.top()},
                                 Point{left + width, header_rect.bottom()},
                                 line_color,
                                 1.0f);
        }
        if (lifted)
        {
            renderer.stroke_line(Point{left, header_rect.top()}, Point{left, header_rect.bottom()}, line_color, 1.0f);
        }
        if (c == resizing_)
        {
            // The line on the divider being dragged.
            if (subtle || contrast)
            {
                renderer.stroke_line(Point{left + width, header_rect.top()},
                                     Point{left + width, header_rect.bottom()},
                                     subtle ? theme.palette.control_strong_stroke_default : theme.colors().selection,
                                     1.0f);
            }
            else
            {
                renderer.stroke_line(Point{left + width, header_rect.top()},
                                     Point{left + width, header_rect.bottom()},
                                     theme.colors().selection,
                                     2.0f);
            }
        }
    };

    const bool dragging    = drag_.dragging && drag_.column < actual_widths_.size();
    const auto draw_header = [&](std::size_t c)
    {
        if (c >= actual_widths_.size() || !columns_[c].visible || (dragging && c == drag_.column))
        {
            return;
        }
        // Where it is, or slid aside for a drag passing it.
        draw_header_at(c, inner_rect().left() + column_left(c) + header_shift(c), false);
    };
    for_each_column_in_paint_order(renderer, header_rect.top(), header_rect.height, draw_header);
    if (dragging)
    {
        renderer.push_clip(header_rect);
        draw_header_at(drag_.column, drag_left(), true);
        renderer.pop_clip();
    }
    renderer.stroke_line(Point{inner_rect().left(), header_rect.bottom()},
                         Point{inner_rect().right(), header_rect.bottom()},
                         line_color,
                         1.0f);

    list_->render(renderer, context);
    if (sticky_row_ && sticky_rect_.height > 0.0f)
    {
        renderer.push_clip(list_->viewport_rect());
        sticky_row_->render(renderer, context);
        renderer.pop_clip();
    }
    if (empty_content_ && kept_count_ == 0)
    {
        empty_content_->render(renderer, context);
    }
    if (hbar_shown())
    {
        hbar_.render(renderer, theme, hbar_viewport(), content_width(), horizontal_offset_);
    }
    if (horizontal_gutter_ > 0.0f && list_->right_gutter() > 0.0f)
    {
        // The cell where the two era bars meet.
        const Rect body = body_rect();
        renderer.fill_rounded_rect(Rect{body.right() - list_->right_gutter(),
                                        body.bottom() - horizontal_gutter_,
                                        list_->right_gutter(),
                                        horizontal_gutter_},
                                   0.0f,
                                   detail::controls(theme).gutter_scroll_bar->corner);
    }

    // The grid line color round the whole table, inside the bounds.
    stroke_rounded_rect_inside(renderer, bounds(), theme.corner_radius, grid_line_color(theme), BorderThickness);
}

TableViewControl::RingPlace TableViewControl::ring_place() const
{
    if (editor_ != nullptr)
    {
        return {}; // an open editor shows focus itself
    }
    const Rect body     = list_->viewport_rect();
    const auto row_rect = [&](std::size_t position)
    {
        const float top = body.top() + list_->item_top(position) - list_->scroll_offset();
        return Rect{body.left(), top, body.width, list_->item_extent(position)};
    };
    // A ring on a part of the table (a row, a cell, a header cell) goes inside it, cut to the
    // body or the header strip: outside, the next row would cover it.
    const auto inside = [&](const Rect& rect, const Rect& view, bool rounded) -> std::optional<RingPlace>
    {
        const Rect visible = intersection(rect, view);
        return visible.empty() ? std::nullopt : std::optional<RingPlace>{RingPlace{visible, true, rounded}};
    };
    // A column header with the keyboard on it.
    if (header_cursor_ < actual_widths_.size())
    {
        const Rect strip{inner_rect().left(), inner_rect().top(), inner_rect().width, header_height_};
        return inside(Rect{strip.left() + column_left(header_cursor_), strip.top(), actual_widths_[header_cursor_], header_height_},
                      strip,
                      false)
            .value_or(RingPlace{});
    }
    // A group header with the cursor is ringed whatever the mode.
    if (cursor_header_ != detail::NoIndex)
    {
        if (const auto place = inside(row_rect(cursor_position()), body, true))
        {
            return *place;
        }
    }
    // While editing is possible the current cell is what the keys act on, so it takes the ring.
    if (cursor_header_ == detail::NoIndex && !read_only_ && current_column_ < actual_widths_.size())
    {
        if (const std::size_t position = cursor_position(); position != detail::NoIndex)
        {
            const Rect row = row_rect(position);
            if (const auto place = inside(Rect{inner_rect().left() + column_left(current_column_),
                                               row.top(),
                                               actual_widths_[current_column_],
                                               row.height},
                                          body,
                                          false))
            {
                return *place;
            }
        }
    }
    // Single selection is the cursor, so the ring goes round the grid; the other modes ring the
    // row the arrow keys are on.
    if (cursor_header_ == detail::NoIndex && selection_mode_ != SelectionMode::Single && cursor_ != detail::NoIndex &&
        row_position(cursor_) != detail::NoIndex)
    {
        if (const auto place = inside(row_rect(row_position(cursor_)), body, true))
        {
            return *place;
        }
    }
    return RingPlace{bounds(), false, false};
}

Rect TableViewControl::focus_ring_rect(const Theme& /*theme*/) const
{
    return ring_place().rect;
}

float TableViewControl::focus_ring_corner_radius(const Theme& theme) const
{
    return ring_place().rounded ? theme.corner_radius : 0.0f;
}

bool TableViewControl::focus_ring_inside() const
{
    return ring_place().inside;
}

// ---- input ----

bool TableViewControl::pointer_override(const PointerEvent& e)
{
    if (!is_enabled())
    {
        return false;
    }

    // The horizontal scroll bar gets first refusal, as the vertical one does inside the list.
    if (e.action != PointerAction::Wheel && hbar_shown())
    {
        float offset = horizontal_offset_;
        if (hbar_.handle_pointer(e, hbar_viewport(), content_width(), offset))
        {
            set_horizontal_offset(offset);
            return true;
        }
    }

    // A divider drag in progress owns the pointer (it is captured from the press).
    if (resizing_ != detail::NoIndex)
    {
        if (e.action == PointerAction::Move)
        {
            const TableViewColumn& column = columns_[resizing_];
            const float            width  = clamp_width(resize_start_w_ + (e.position.x - resize_start_x_), column);
            if (column.width.unit != GridUnit::Dip || column.width.value != width)
            {
                apply_column_width(resizing_, width);
                if (on_column_resized_)
                {
                    on_column_resized_(TableViewColumnResizedArgs{.column = resizing_, .width = width});
                }
            }
        }
        else if (e.action == PointerAction::Up && e.button == PointerButton::Left)
        {
            resizing_ = detail::NoIndex;
            mark_dirty(DirtyFlags::Visual);
        }
        else if (e.action == PointerAction::Leave)
        {
            cancel_resize(); // the capture ended without a release
        }
        return true;
    }

    // A press anywhere else in the table closes an open edit first, as focus moving off the editor
    // does; a rejected value keeps the editor, and the press goes no further.
    const bool opened_now = e.action == PointerAction::Down && std::exchange(opened_by_press_, false);
    if (editor_ != nullptr && !opened_now && e.action == PointerAction::Down && e.button == PointerButton::Left &&
        bounds().contains(e.position) && !editor_->bounds().contains(e.position) && !commit_edit())
    {
        return false;
    }

    // A header press that may become a drag moving its column.
    if (drag_.column != detail::NoIndex)
    {
        if (e.action == PointerAction::Move)
        {
            drag_.pointer_x = e.position.x;
            if (!drag_.dragging && std::abs(e.position.x - drag_.press_x) > ColumnDragThreshold)
            {
                const ReorderSlots slots = editor_ == nullptr ? reorder_slots(drag_.column, true) : ReorderSlots{};
                if (!slots.movable())
                {
                    drag_ = ColumnDrag{};
                }
                else
                {
                    drag_.dragging  = true;
                    drag_.others    = slots.others;
                    drag_.own_slot  = slots.own;
                    drag_.min_slot  = slots.min;
                    drag_.max_slot  = slots.max;
                    hovered_header_ = detail::NoIndex;
                }
            }
            if (drag_.dragging)
            {
                update_slides(false);
                return true;
            }
        }
        else if (e.action == PointerAction::Up && e.button == PointerButton::Left && drag_.dragging)
        {
            // The drop: no click, so no sort.
            const std::size_t column = drag_.column;
            const std::size_t slot   = drag_slot();
            header_down_             = detail::NoIndex;
            pressed_header_          = detail::NoIndex;
            (void)reorder_to_slot(column, slot);
            cancel_column_drag();
            update_ghost(true);
            return true;
        }
        else if (e.action == PointerAction::Leave)
        {
            cancel_column_drag(); // the capture ended without a release
        }
        else if (e.action == PointerAction::Up)
        {
            drag_ = ColumnDrag{}; // a plain click
        }
    }

    // The header under the pointer, for its hover look.
    if (e.action == PointerAction::Move || e.action == PointerAction::Leave)
    {
        const std::size_t hovered = e.action == PointerAction::Leave ? detail::NoIndex : header_at(e.position);
        if (hovered != hovered_header_)
        {
            hovered_header_ = hovered;
            mark_dirty(DirtyFlags::Visual);
            update_ghost(false);
        }
    }

    const bool in_header = header_at(e.position) != detail::NoIndex;
    if (e.action == PointerAction::Down && header_cursor_ != detail::NoIndex)
    {
        header_cursor_ = detail::NoIndex; // the pointer takes over from the keyboard
        mark_dirty(DirtyFlags::Visual);
    }
    if (e.action == PointerAction::Down && e.button == PointerButton::Left && in_header)
    {
        if (const std::size_t divider = divider_at(e.position); divider != detail::NoIndex)
        {
            // A double-click with the mouse fits the column to its content.
            if (e.click_count >= 2 && e.device == PointerDeviceType::Mouse)
            {
                fit_column(divider);
                return true;
            }
            resizing_        = divider;
            resize_start_x_  = e.position.x;
            resize_start_w_  = actual_widths_[divider];
            resize_authored_ = columns_[divider].width;
            resize_holds_    = star_holds_;
            lock_star_columns_before(divider);
            mark_dirty(DirtyFlags::Visual);
            return true; // the drag keeps the pointer until the release
        }
        const std::size_t header = header_at(e.position);
        header_down_             = header;
        if (can_user_sort_columns_ && columns_[header].can_sort)
        {
            pressed_header_ = header;
            update_ghost(true);
        }
        if (can_user_reorder_columns_ && reorder_slots(header, false).movable())
        {
            drag_ = ColumnDrag{.column = header, .press_x = e.position.x, .pointer_x = e.position.x};
        }
        return false;
    }
    if (e.action == PointerAction::Up && e.button == PointerButton::Left && header_down_ != detail::NoIndex)
    {
        const std::size_t down    = std::exchange(header_down_, detail::NoIndex);
        const std::size_t pressed = std::exchange(pressed_header_, detail::NoIndex);
        if (header_at(e.position) == down)
        {
            // The click is the keyboard's place now: the header takes it on the release.
            if (header_actionable(down))
            {
                set_header_cursor(down);
            }
            if (pressed == down)
            {
                (void)toggle_sort_direction(pressed);
            }
        }
        update_ghost(true);
        mark_dirty(DirtyFlags::Visual);
        return false;
    }

    update_sticky_header();
    prune_cells();
    return false;
}

void TableViewControl::handled_pointer_override(const PointerEvent& e)
{
    (void)pointer_override(e);
}

void TableViewControl::hit_test_children(Point /*p*/, std::vector<Element*>& out) const
{
    // The pinned group header takes a press on it; the rows under it do not.
    if (sticky_row_ && sticky_rect_.height > 0.0f)
    {
        out.push_back(sticky_row_.get());
    }
    if (empty_content_ && kept_count_ == 0)
    {
        out.push_back(empty_content_.get());
    }
    for (auto it = realized_headers_.rbegin(); it != realized_headers_.rend(); ++it)
    {
        out.push_back(it->second.get());
    }
    if (item_menu_ && detail::TreeAccess::popup_request(*item_menu_) != nullptr)
    {
        out.push_back(item_menu_.get());
    }
    // The rows list their own cells and the editor.
    out.push_back(list_.get());
}

bool TableViewControl::covers_children_at(Point p) const
{
    // The horizontal scroll bar sits over the rows.
    return hbar_shown() && hbar_.scrollable(hbar_viewport(), content_width()) &&
           hbar_.band_bounds(hbar_viewport()).contains(p);
}

bool TableViewControl::wheel_override(const PointerEvent& e)
{
    if (!is_enabled())
    {
        return false;
    }
    // Shift turns the wheel sideways only while there is something to scroll sideways.
    if (e.horizontal_wheel || (e.modifiers.shift && horizontal_extent() > 0.0f))
    {
        // Sideways: the columns, when they overflow; otherwise left to whatever scrolls around.
        if (!bounds().contains(e.position) || horizontal_extent() <= 0.0f)
        {
            return false;
        }
        const float before = horizontal_offset_;
        set_horizontal_offset(horizontal_offset_ + e.wheel_delta);
        return horizontal_offset_ != before;
    }
    return false; // the rows scrolled already when they could
}

bool TableViewControl::key_override(const KeyEvent& e)
{
    if (resizing_ != detail::NoIndex && e.key == Key::Escape)
    {
        if (e.action == KeyAction::Down)
        {
            cancel_resize();
        }
        return true;
    }
    if (drag_.dragging && e.key == Key::Escape)
    {
        if (e.action == KeyAction::Down)
        {
            cancel_column_drag(); // the column goes back
        }
        return true;
    }

    const bool handled = key_handled(e, takes_arrow_key(e.key), takes_enter_key(), takes_shortcut(e));
    if (!is_focused())
    {
        return false; // a key bubbling up from inside: this control reads only its own
    }
    // An open editor has the keys: Enter and Escape close it, the rest are its own (navigation
    // would scroll the edited row away under it).
    if (editor_ != nullptr)
    {
        if (!is_enabled() || !is_focused())
        {
            return handled;
        }
        if (e.action == KeyAction::Down && e.key == Key::Enter)
        {
            (void)commit_edit(); // a rejected value keeps the editor, and the key
            return handled;
        }
        if (e.key == Key::Tab && !e.modifiers.ctrl)
        {
            if (e.action == KeyAction::Down)
            {
                tab_edit(!e.modifiers.shift);
            }
            return true;
        }
        if (e.action == KeyAction::Down && e.key == Key::Escape)
        {
            // An Escape that closed the editor's own popup was the editor's.
            if (!std::exchange(escape_closes_popup_, false))
            {
                (void)cancel_edit();
            }
            return handled;
        }
        if (edit_target_ != nullptr)
        {
            edit_target_->handle_key(e);
        }
        return handled;
    }

    // Space sorts on its release, so a held key never sorts again.
    if (is_enabled() && header_cursor_ != detail::NoIndex && e.key == Key::Space && e.action == KeyAction::Up)
    {
        const std::size_t column = std::min(header_cursor_, columns_.size() - 1);
        if (can_user_sort_columns_ && columns_[column].can_sort)
        {
            (void)toggle_sort_direction(column);
        }
        return handled;
    }
    if (!is_enabled() || !is_focused() || e.action != KeyAction::Down)
    {
        return handled;
    }
    if (header_cursor_ != detail::NoIndex)
    {
        handle_header_key(e);
        return handled;
    }
    if (order_.empty())
    {
        if (e.key == Key::ArrowUp)
        {
            enter_headers();
        }
        return handled;
    }

    const std::size_t count   = order_.size();
    const std::size_t current = cursor_position();
    const auto        page    = static_cast<std::size_t>(
        std::max(1.0f, row_height_ > 0.0f ? std::floor(list_->bounds().height / row_height_) : 1.0f));

    std::optional<std::size_t> target;
    switch (e.key)
    {
        case Key::ArrowUp:
            if (current == 0 && !e.modifiers.shift && !e.modifiers.ctrl && enter_headers())
            {
                return handled;
            }
            // With Shift or Ctrl, or no headers to go to, the first row is as far up as it goes.
            target = current == detail::NoIndex || current == 0 ? 0 : current - 1;
            break;
        case Key::ArrowDown:
            target = current == detail::NoIndex ? 0 : std::min(current + 1, count - 1);
            break;
        case Key::Home:
            target = 0;
            break;
        case Key::End:
            target = count - 1;
            break;
        case Key::PageUp:
            target = current == detail::NoIndex ? 0 : (current > page ? current - page : 0);
            break;
        case Key::PageDown:
            target = current == detail::NoIndex ? std::min(page - 1, count - 1) : std::min(current + page, count - 1);
            break;
        case Key::F2:
        {
            // The keyboard's row and the current column; the first editable column before any.
            const std::size_t row = current != detail::NoIndex ? row_at(current) : row_at(first_row_position());
            if (row != detail::NoIndex && !read_only_)
            {
                (void)begin_edit(row, current_column_ != detail::NoIndex ? current_column_ : first_editable_column());
            }
            return handled;
        }
        case Key::Enter:
            if (cursor_header_ != detail::NoIndex)
            {
                toggle_group(cursor_header_);
            }
            return handled;
        case Key::Space:
        {
            if (cursor_header_ != detail::NoIndex)
            {
                toggle_group(cursor_header_);
                return handled;
            }
            const std::size_t position = current == detail::NoIndex ? first_row_position() : current;
            if (position == detail::NoIndex || order_[position] == detail::NoIndex)
            {
                return handled;
            }
            const std::size_t row = order_[position];
            cursor_               = row;
            if (selection_mode_ == SelectionMode::Multiple ||
                (selection_mode_ == SelectionMode::Extended && e.modifiers.ctrl))
            {
                std::vector<std::size_t> rows = selection_;
                if (is_row_selected(row))
                {
                    std::erase(rows, row);
                }
                else
                {
                    rows.push_back(row);
                }
                anchor_ = row; // before the event: its handler may replace the rows
                replace_selection(std::move(rows));
            }
            else
            {
                anchor_ = row;
                replace_selection({row});
            }
            mark_dirty(DirtyFlags::Visual);
            return handled;
        }
        case Key::Multiply:
            // Everything under the keyboard's row.
            if (const std::size_t row = row_at(current); row != detail::NoIndex && !parent_.empty())
            {
                expand_row_subtree(row);
            }
            return handled;
        case Key::ArrowLeft:
        case Key::ArrowRight:
        {
            const bool        right = e.key == Key::ArrowRight;
            const std::size_t row   = row_at(current);
            // While editing is possible the tree keys work on the first column only, and the other
            // columns keep Left and Right for moving between them.
            const bool on_tree_column = read_only_ || current_column_ == detail::NoIndex ||
                                        current_column_ == lead_column();
            if (cursor_header_ == detail::NoIndex && row != detail::NoIndex && !parent_.empty() && on_tree_column &&
                !e.modifiers.shift && !e.modifiers.ctrl && !e.modifiers.alt)
            {
                // As in a TreeView: Right expands, Left collapses, then goes up to the parent row.
                if (right && row_has_children(row) && !is_row_expanded(row))
                {
                    set_row_expanded(row, true);
                    return handled;
                }
                if (!right && is_row_expanded(row))
                {
                    set_row_expanded(row, false);
                    return handled;
                }
                if (!right && parent_[row] != detail::NoIndex && row_position(parent_[row]) != detail::NoIndex)
                {
                    move_cursor(row_position(parent_[row]), false, false);
                    return handled;
                }
            }
            if (cursor_header_ != detail::NoIndex)
            {
                // As in a TreeView: Right expands, Left collapses.
                set_group_expanded(cursor_header_, right);
            }
            else if (!read_only_ && !columns_.empty())
            {
                // The next shown column that way, in display order, or where it is. With no
                // current column either key goes to the first shown one.
                const std::size_t at   = column_display_index(current_column_);
                std::size_t       next = detail::NoIndex;
                if (right || current_column_ == detail::NoIndex)
                {
                    for (std::size_t p = current_column_ == detail::NoIndex ? 0 : at + 1; p < column_order_.size(); ++p)
                    {
                        if (columns_[column_order_[p]].visible)
                        {
                            next = column_order_[p];
                            break;
                        }
                    }
                }
                else
                {
                    for (std::size_t p = std::min(at, column_order_.size()); p-- > 0;)
                    {
                        if (columns_[column_order_[p]].visible)
                        {
                            next = column_order_[p];
                            break;
                        }
                    }
                }
                if (next != detail::NoIndex)
                {
                    set_current_column(next);
                }
            }
            else
            {
                set_horizontal_offset(horizontal_offset_ + (right ? HorizontalKeyStep : -HorizontalKeyStep));
            }
            return handled;
        }
        default:
            return handled;
    }
    move_cursor(*target, e.modifiers.shift, e.modifiers.ctrl);
    return handled;
}

void TableViewControl::handle_header_key(const KeyEvent& e)
{
    const std::size_t column = std::min(header_cursor_, columns_.size() - 1);
    switch (e.key)
    {
        case Key::ArrowLeft:
        case Key::ArrowRight:
        {
            const bool right = e.key == Key::ArrowRight;
            if (e.modifiers.ctrl && e.modifiers.shift && !e.modifiers.alt)
            {
                // Moves the column one place, when it may; the chord never moves the keyboard.
                if (can_user_reorder_columns_ && !drag_.dragging)
                {
                    const ReorderSlots slots = reorder_slots(column, false);
                    if (right ? slots.max > slots.own : slots.min < slots.own)
                    {
                        (void)reorder_to_slot(column, right ? slots.own + 1 : slots.own - 1);
                        scroll_column_into_view(column);
                    }
                }
            }
            else if (e.modifiers.alt)
            {
                const float step = HeaderKeyResizeStep * (e.modifiers.shift ? HeaderKeyResizeShiftSteps : 1.0f);
                resize_column_by(column, right ? step : -step);
            }
            else if (const std::size_t next = next_actionable_header(column, right); next != detail::NoIndex)
            {
                set_header_cursor(next);
            }
            return;
        }
        case Key::Home:
            set_header_cursor(next_actionable_header(detail::NoIndex, true));
            return;
        case Key::End:
            set_header_cursor(next_actionable_header(columns_.size(), false));
            return;
        case Key::Enter:
            if (can_user_sort_columns_ && columns_[column].can_sort)
            {
                (void)toggle_sort_direction(column);
            }
            return;
        case Key::ArrowDown:
            header_cursor_  = detail::NoIndex;
            current_column_ = column;
            mark_dirty(DirtyFlags::Visual);
            update_ghost(true);
            if (!order_.empty())
            {
                // Back to the row the keyboard was on, else the selected one, if in view; else the
                // first row in view, so the rows never jump.
                const float       offset = list_->scroll_offset();
                const std::size_t first  = std::min(list_->index_at(offset), order_.size() - 1);
                const std::size_t last = std::min(order_.size(), list_->index_at(offset + list_->bounds().height) + 1);
                const auto        in_view = [&](std::size_t row)
                {
                    const std::size_t position = row_position(row);
                    return position != detail::NoIndex && position >= first && position < last;
                };
                std::size_t target = first;
                if (cursor_ != detail::NoIndex && in_view(cursor_))
                {
                    target = row_position(cursor_);
                }
                else if (first_selected_row() != detail::NoIndex && in_view(first_selected_row()))
                {
                    target = row_position(first_selected_row());
                }
                move_cursor(target, false, false);
            }
            return;
        default:
            return;
    }
}

bool TableViewControl::header_actionable(std::size_t column) const
{
    return column < columns_.size() && columns_[column].visible &&
           ((can_user_sort_columns_ && columns_[column].can_sort) ||
            (can_user_resize_columns_ && columns_[column].can_resize && !resize_pinned(column)) ||
            reorder_slots(column, false).movable());
}

std::size_t TableViewControl::next_actionable_header(std::size_t from, bool forward) const
{
    // `from` may be one before the first column (NoIndex) or one past the last; the walk is in
    // display order.
    const std::size_t at = from == detail::NoIndex   ? detail::NoIndex
                           : from >= columns_.size() ? column_order_.size()
                                                     : column_display_index(from);
    if (forward)
    {
        for (std::size_t p = at == detail::NoIndex ? 0 : at + 1; p < column_order_.size(); ++p)
        {
            if (header_actionable(column_order_[p]))
            {
                return column_order_[p];
            }
        }
        return detail::NoIndex;
    }
    for (std::size_t p = std::min(at, column_order_.size()); p-- > 0;)
    {
        if (header_actionable(column_order_[p]))
        {
            return column_order_[p];
        }
    }
    return detail::NoIndex;
}

bool TableViewControl::enter_headers()
{
    // The current column's header when it does something, else the first one that does.
    const std::size_t column = header_actionable(current_column_) ? current_column_
                                                                  : next_actionable_header(detail::NoIndex, true);
    if (column == detail::NoIndex)
    {
        return false;
    }
    set_header_cursor(column);
    return true;
}

void TableViewControl::set_header_cursor(std::size_t column)
{
    if (columns_.empty() || column == detail::NoIndex)
    {
        return;
    }
    header_cursor_ = std::min(column, columns_.size() - 1);
    scroll_column_into_view(header_cursor_);
    mark_dirty(DirtyFlags::Visual);
    update_ghost(true);
}

void TableViewControl::lock_star_columns_before(std::size_t column)
{
    if (star_holds_.size() != columns_.size())
    {
        star_holds_.assign(columns_.size(), NoHold);
    }
    for (std::size_t p = 0; p < column_display_index(column) && p < column_order_.size(); ++p)
    {
        const std::size_t c = column_order_[p];
        if (c < actual_widths_.size() && columns_[c].width.unit == GridUnit::Fraction && std::isnan(star_holds_[c]))
        {
            star_holds_[c] = actual_widths_[c];
        }
    }
    hold_viewport_ = view_width();
}

float TableViewControl::content_width_of(std::size_t c, std::size_t first, std::size_t last, const MeasureContext& context) const
{
    const Thickness cpad       = cell_padding(context.theme, row_height_);
    float           width      = context.measurer.measure(columns_[c].header, header_text_style(context.theme)).width +
                                 cpad.horizontal() + sort_indicator_room(c, context.theme);
    const TextStyle cell_style = cell_text_style(context.theme);
    for (std::size_t p = first; p < last && p < order_.size(); ++p)
    {
        const std::size_t row = order_[p];
        if (row == detail::NoIndex)
        {
            continue;
        }
        if (const RealizedRow* cells = realize_cells(row); cells != nullptr && c < cells->cells.size() && cells->cells[c])
        {
            // The padding template_rect() takes off, the tree's indent and chevron included.
            width = std::max(width,
                             cells->cells[c]->measure({Unbounded, row_height_}, context).width +
                                 (fluent_metrics(context.theme) ? lead_padding(c, cpad, context.theme, row).horizontal()
                                                                : tree_lead(c, row, context.theme)));
            continue;
        }
        const auto& text = rows_[row];
        if (c < text.size())
        {
            width = std::max(width,
                             context.measurer.measure(text[c], cell_style).width +
                                 lead_padding(c, cpad, context.theme, row).horizontal());
        }
    }
    return std::ceil(width);
}

void TableViewControl::fit_column(std::size_t column)
{
    if (measurer_ == nullptr || theme_ == nullptr || column >= columns_.size())
    {
        return;
    }
    const float       offset = list_->scroll_offset();
    const std::size_t first  = std::min(order_.size(), list_->index_at(offset));
    const std::size_t last   = std::min(order_.size(), list_->index_at(offset + list_->bounds().height) + 1);
    // As a drag to that width: within the bounds, the fractions before it held, and fixed after.
    const float width = clamp_width(content_width_of(column, first, last, MeasureContext{*measurer_, *theme_}),
                                    columns_[column]);
    lock_star_columns_before(column);
    apply_column_width(column, width);
    if (on_column_resized_)
    {
        on_column_resized_(TableViewColumnResizedArgs{.column = column, .width = width});
    }
}

void TableViewControl::cancel_resize()
{
    if (resizing_ == detail::NoIndex)
    {
        return;
    }
    // The width the column had before the drag, Auto and fractions included, and the holds.
    const std::size_t column = std::exchange(resizing_, detail::NoIndex);
    const bool        moved  = columns_[column].width != resize_authored_; // a move reported a width
    apply_column_width(column, resize_authored_);
    star_holds_ = resize_holds_;
    if (moved && on_column_resized_ && column < actual_widths_.size())
    {
        on_column_resized_(TableViewColumnResizedArgs{.column = column, .width = resize_start_w_});
    }
    mark_dirty(DirtyFlags::Layout | DirtyFlags::Visual);
}

void TableViewControl::release_star_holds()
{
    star_holds_.clear();
}

bool TableViewControl::resize_pinned(std::size_t column) const
{
    const TableViewColumn& col = columns_[column];
    if (col.min_width >= col.max_width)
    {
        return true;
    }
    if (col.width.unit != GridUnit::Fraction)
    {
        return false;
    }
    // A star column takes its room from a later shown star column the user may resize.
    for (std::size_t p = column_display_index(column) + 1; p < column_order_.size(); ++p)
    {
        const std::size_t c = column_order_[p];
        if (columns_[c].width.unit == GridUnit::Fraction && columns_[c].can_resize && columns_[c].visible)
        {
            return false;
        }
    }
    return true;
}

void TableViewControl::resize_column_by(std::size_t column, float delta)
{
    if (!can_user_resize_columns_ || column >= columns_.size() || column >= actual_widths_.size() ||
        !columns_[column].can_resize || resize_pinned(column))
    {
        return;
    }
    const float width = clamp_width(actual_widths_[column] + delta, columns_[column]);
    if (width == actual_widths_[column])
    {
        return;
    }
    lock_star_columns_before(column);
    apply_column_width(column, width);
    scroll_column_into_view(column);
    if (on_column_resized_)
    {
        on_column_resized_(TableViewColumnResizedArgs{.column = column, .width = width});
    }
}

bool TableViewControl::text_override(const TextInputEvent& text_event)
{
    const std::string_view text = text_event.text;
    if (editor_ != nullptr && edit_target_ != nullptr && is_enabled() && is_focused())
    {
        edit_target_->handle_text(text);
    }
    return true;
}

bool TableViewControl::takes_shortcut(const KeyEvent& e) const
{
    // An open editor keeps the text-editing keys an app-wide shortcut would otherwise take.
    if (editor_ == nullptr || edit_target_ == nullptr)
    {
        return false;
    }
    switch (e.key)
    {
        case Key::Delete:
        case Key::Backspace:
        case Key::Home:
        case Key::End:
            return true;
        case Key::A:
        case Key::C:
        case Key::X:
        case Key::V:
        case Key::Z:
        case Key::Y:
            return e.modifiers.ctrl && !e.modifiers.shift;
        default:
            return false;
    }
}

bool TableViewControl::handle_shortcut(const KeyEvent& e)
{
    // Window closes open popups on Escape before the focused element sees the key.
    if (e.action == KeyAction::Down && e.key == Key::Escape)
    {
        std::vector<Element*> owners;
        if (editor_ != nullptr)
        {
            detail::TreeAccess::collect_live(*editor_, owners);
        }
        escape_closes_popup_ = std::ranges::any_of(owners,
                                                   [](const Element* owner)
                                                   { return detail::TreeAccess::popup_request(*owner) != nullptr; });
    }
    return Element::handle_shortcut(e);
}

// ---- focus ----

void TableViewControl::collect_focusables(std::vector<Element*>& out)
{
    if (focusable())
    {
        out.push_back(this);
    }
    if (!is_enabled())
    {
        return; // a disabled table takes no input, its cells' included
    }
    // The template cells in view order, whatever order their rows came into view in.
    std::vector<RealizedRow*> rows;
    rows.reserve(realized_.size());
    for (RealizedRow& entry : realized_)
    {
        rows.push_back(&entry);
    }
    for (const auto& entry : realized_headers_)
    {
        out.push_back(entry.second.get());
    }
    std::ranges::sort(rows, {}, [this](const RealizedRow* entry) { return row_position(entry->row); });
    for (RealizedRow* entry : rows)
    {
        for (const std::size_t c : column_order_) // left to right as shown, moved columns included
        {
            if (c < entry->cells.size() && entry->cells[c] && columns_[c].visible)
            {
                entry->cells[c]->collect_focusables(out);
            }
        }
    }
    if (empty_content_ && kept_count_ == 0)
    {
        empty_content_->collect_focusables(out);
    }
}

// ---- tree ----

std::vector<MenuItem> TableViewControl::body_menu(std::size_t place, std::size_t column)
{
    if (place >= order_.size())
    {
        return {};
    }
    if (is_group_header(place))
    {
        const std::size_t group = position_group(place);
        if (!group_header_menu_)
        {
            return {};
        }
        std::vector<MenuItem> entries = group_header_menu_(group);
        if (!entries.empty())
        {
            cursor_header_ = group;
        }
        return entries;
    }
    // The cell's menu, else the row's. The request moves the keyboard there and selects a row
    // that isn't selected yet, so the menu acts on the row it was opened on.
    const std::size_t     row = order_[place];
    std::vector<MenuItem> entries;
    if (cell_menu_ && column < columns_.size())
    {
        entries = cell_menu_(row, column);
    }
    if (entries.empty() && item_context_menu_)
    {
        entries = item_context_menu_(row);
    }
    if (!entries.empty())
    {
        cursor_        = row;
        cursor_header_ = detail::NoIndex;
        if (column < columns_.size())
        {
            current_column_ = column;
        }
        mark_dirty(DirtyFlags::Visual);
        if (!is_row_selected(row))
        {
            select_row(row);
        }
    }
    return entries;
}

bool TableViewControl::raise_context_requested(std::optional<Point> position)
{
    if (editor_ != nullptr)
    {
        return Element::raise_context_requested(position); // the editor's own, or nothing
    }
    const Rect            body = list_->viewport_rect();
    std::vector<MenuItem> entries;
    Point                 at          = position.value_or(bounds().center());
    const auto            header_menu = [&](std::size_t column)
    {
        if (header_menu_)
        {
            entries = header_menu_(column);
        }
        if (!entries.empty())
        {
            header_cursor_ = column;
            mark_dirty(DirtyFlags::Visual);
        }
    };
    if (position)
    {
        if (const std::size_t header = header_at(*position); header != detail::NoIndex)
        {
            header_menu(header);
        }
        else if (sticky_row_ && sticky_rect_.height > 0.0f && sticky_rect_.contains(*position))
        {
            entries = body_menu(sticky_position_, detail::NoIndex); // the pinned group header, not the row under it
        }
        else if (row_height_ > 0.0f && body.contains(*position))
        {
            entries = body_menu(list_->index_at(position->y - body.top() + list_->scroll_offset()), column_at(position->x));
        }
    }
    else if (header_cursor_ < columns_.size())
    {
        // Shift+F10 or the Menu key: at the header or the cell the keyboard is on.
        header_menu(header_cursor_);
        at = Point{inner_rect().left() + column_left(header_cursor_) + column_actual_width(header_cursor_) * 0.5f,
                   inner_rect().top() + header_height_ * 0.5f};
    }
    else if (const std::size_t place = cursor_position(); place != detail::NoIndex)
    {
        entries         = body_menu(place, current_column_);
        const float top = body.top() + list_->item_top(place) - list_->scroll_offset();
        const float x = current_column_ < columns_.size()
                            ? inner_rect().left() + column_left(current_column_) + column_actual_width(current_column_) * 0.5f
                            : body.left() + body.width * 0.5f;
        at = Point{x, top + list_->item_extent(place) * 0.5f};
    }
    if (entries.empty() && table_menu_)
    {
        entries = table_menu_();
    }
    if (entries.empty())
    {
        return Element::raise_context_requested(position);
    }
    detail::show_context_menu(item_menu_, *this, std::move(entries), at);
    return true;
}

void TableViewControl::clear_dirty_override(DirtyFlags flags)
{
    if (item_menu_)
    {
        clear_dirty_of(*item_menu_, flags); // listed as a child only while it shows
    }
}

void TableViewControl::for_each_child(ChildVisitor visit) const
{
    visit(*list_);
    if (item_menu_ && detail::TreeAccess::popup_request(*item_menu_) != nullptr)
    {
        visit(*item_menu_);
    }
    for (const auto& entry : realized_headers_)
    {
        visit(*entry.second);
    }
    if (empty_content_ && kept_count_ == 0)
    {
        visit(*empty_content_);
    }
    for (const RealizedRow& entry : realized_)
    {
        for (const auto& cell : entry.cells)
        {
            if (cell)
            {
                visit(*cell);
            }
        }
    }
    if (editor_)
    {
        visit(*editor_);
    }
}

void TableViewControl::update_ghost(bool instant)
{
    const auto offers = [this](std::size_t c)
    { return c < columns_.size() && can_user_sort_columns_ && columns_[c].can_sort && c != sort_column_; };
    std::size_t target = detail::NoIndex;
    if (is_enabled())
    {
        if (offers(pressed_header_))
        {
            target = pressed_header_;
        }
        else if (offers(hovered_header_))
        {
            target = hovered_header_;
        }
        else if (is_focused() && offers(header_cursor_))
        {
            target  = header_cursor_;
            instant = true; // the keyboard shows it at once
        }
    }
    if (target == ghost_column_)
    {
        if (instant && ghost_fade_ < 1.0f)
        {
            ghost_fade_ = 1.0f;
            mark_dirty(DirtyFlags::Visual);
        }
        return;
    }
    ghost_column_    = target;
    const bool fades = !instant && animations_enabled() && theme_ != nullptr && theme_->animations_enabled &&
                       !fluent_contrast(*theme_);
    ghost_fade_      = fades ? 0.0f : 1.0f;
    if (fades)
    {
        request_tick();
    }
    mark_dirty(DirtyFlags::Visual);
}

void TableViewControl::tick_override(Duration delta)
{
    bool sliding = false;
    for (HeaderSlide& slide : slides_)
    {
        if (slide.elapsed < 1.0)
        {
            slide.elapsed = std::min(1.0, slide.elapsed + animation_delta(delta) / HeaderSlideTime);
            sliding       = sliding || slide.elapsed < 1.0;
            mark_dirty(DirtyFlags::Visual);
        }
    }
    if (sliding)
    {
        request_tick();
    }
    if (ghost_fade_ < 1.0f)
    {
        ghost_fade_ = std::min(1.0f, ghost_fade_ + static_cast<float>(animation_delta(delta) / SelectionFadeTime));
        mark_dirty(DirtyFlags::Visual);
        if (ghost_fade_ < 1.0f)
        {
            request_tick();
        }
    }
    if (selection_fade_ < 1.0f)
    {
        selection_fade_ = std::min(1.0f, selection_fade_ + static_cast<float>(animation_delta(delta) / SelectionFadeTime));
        mark_dirty(DirtyFlags::Visual);
        if (selection_fade_ < 1.0f)
        {
            request_tick();
        }
        else
        {
            fading_rows_.clear();
        }
    }
    if (hbar_.update(delta))
    {
        mark_dirty(DirtyFlags::Visual);
    }
    if (const std::optional<Duration> wait = hbar_.fade_wait();
        wait && hbar_shown() && hbar_.scrollable(hbar_viewport(), content_width()))
    {
        request_tick_in(*wait); // a shown bar waiting to fade wakes the window once for it
    }
    // Focus left while an editor was open and has not come back: the edit commits (and stays open
    // when its value is rejected).
    if (std::exchange(focus_commit_pending_, false) && editor_ != nullptr && !is_focused())
    {
        (void)commit_edit();
    }
}

// ---- automation ----

Element* TableViewControl::realized_row_at(std::size_t position) const
{
    for (std::size_t i = 0; i < list_->visible_count(); ++i)
    {
        if (auto* row = dynamic_cast<TableViewRow*>(list_->visible_item(i)); row != nullptr && row->position() == position)
        {
            return row;
        }
    }
    return nullptr;
}

Element* TableViewControl::header_item_automation(std::size_t column) const
{
    if (!header_automation_)
    {
        header_automation_ = std::make_unique<TableViewHeaderAutomation>(
            const_cast<TableViewControl*>(this)); // NOLINT(cppcoreguidelines-pro-type-const-cast): a cache
    }
    header_automation_->sync();
    return header_automation_->item(column);
}

Element* TableViewControl::automation_focus() const
{
    return cursor_ < rows_.size() ? realized_row_at(row_position(cursor_)) : nullptr;
}

void TableViewControl::automation_children(std::vector<Element*>& out) const
{
    if (empty_content_ && kept_count_ == 0)
    {
        out.push_back(empty_content_.get());
    }
    if (!columns_.empty())
    {
        (void)header_item_automation(0);
        out.push_back(header_automation_.get());
    }
    for (std::size_t i = 0; i < list_->visible_count(); ++i)
    {
        out.push_back(list_->visible_item(i));
    }
    // A template cell or an editor kept while its row is out of view (it holds focus) has no cell
    // to sit under, so it is the table's own child.
    for (const RealizedRow& entry : realized_)
    {
        if (realized_row_at(row_position(entry.row)) != nullptr)
        {
            continue;
        }
        for (const auto& cell : entry.cells)
        {
            if (cell)
            {
                out.push_back(cell.get());
            }
        }
    }
    if (editor_ && realized_row_at(row_position(edit_row_)) == nullptr)
    {
        out.push_back(editor_.get());
    }
}

Element* TableViewControl::automation_parent_of(const Element& child) const
{
    const auto cell_of = [this](std::size_t row, std::size_t column) -> Element*
    {
        auto* realized_row = static_cast<TableViewRow*>(realized_row_at(row_position(row)));
        return realized_row != nullptr ? realized_row->cell_automation(column) : nullptr;
    };
    if (&child == editor_.get())
    {
        return cell_of(edit_row_, edit_column_);
    }
    for (const RealizedRow& entry : realized_)
    {
        for (std::size_t c = 0; c < entry.cells.size(); ++c)
        {
            if (entry.cells[c].get() == &child)
            {
                return cell_of(entry.row, c);
            }
        }
    }
    for (const auto& [group, content] : realized_headers_)
    {
        if (content.get() == &child && group < groups_.size())
        {
            return realized_row_at(groups_[group].header);
        }
    }
    return nullptr;
}

Element* TableViewControl::grid_item(std::size_t row, std::size_t column) const
{
    // `column` counts the columns as they are shown.
    const std::size_t shown = shown_column_at(column);
    if (shown == detail::NoIndex || is_group_header(row))
    {
        return nullptr;
    }
    auto* realized_row = static_cast<TableViewRow*>(realized_row_at(row));
    return realized_row != nullptr ? realized_row->cell_automation(shown) : nullptr;
}

void TableViewControl::table_column_headers(std::vector<Element*>& out) const
{
    for (const std::size_t c : column_order_)
    {
        if (columns_[c].visible)
        {
            out.push_back(header_item_automation(c));
        }
    }
}

void TableViewControl::selected_items(std::vector<Element*>& out) const
{
    for (std::size_t i = 0; i < list_->visible_count(); ++i)
    {
        Element* row = list_->visible_item(i);
        if (const SelectionItemProvider* item = detail::TreeAccess::automation_providers(*row).selection_item;
            item != nullptr && item->item_selected())
        {
            out.push_back(row);
        }
    }
}

} // namespace ui
