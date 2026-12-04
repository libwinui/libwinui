// SPDX-License-Identifier: MIT
#include "winui/core/Geometry.hpp"
#include "winui/core/Input.hpp"
#include "winui/core/Strings.hpp"
#include "winui/render/Renderer.hpp"
#include "winui/render/Text.hpp"
#include "winui/testing/ElementAccess.hpp"
#include "winui/testing/HeadlessUI.hpp"
#include "winui/testing/TestRenderer.hpp"
#include "winui/ui/Element.hpp"
#include "winui/ui/collections/TableView.hpp"
#include "winui/ui/input/CheckBox.hpp"
#include "winui/ui/spec/Control.hpp"
#include "winui/ui/spec/Spec.hpp"
#include "winui/ui/themes/Theme.hpp"

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <cstddef>

using namespace std::chrono_literals;

using namespace ui;
using namespace ui::testing;

namespace
{
void fill(TableViewControl& grid)
{
    grid.set_columns(
        {{.header = "Name", .width = 100.0f}, {.header = "Age", .width = 100.0f}, {.header = "City", .width = 140.0f}});
    grid.set_rows({{"Grace", "85", "Arlington"}, {"Ada", "36", "London"}, {"Alan", "41", "Wilmslow"}});
}

Rect lay_out(TableViewControl& grid, float width = 400.0f, float height = 300.0f)
{
    static HeadlessTextMeasurer m;
    static const Theme          theme = Theme::light();
    (void)grid.measure({width, height}, m, theme);
    grid.arrange({0, 0, width, height});
    return grid.bounds().inset(Thickness{1.0f});
}

// The left edge of `column`'s header where it is shown.
float header_left(const TableViewControl& grid, std::size_t column)
{
    float left = grid.bounds().left() + 1.0f;
    for (const std::size_t c : grid.column_order())
    {
        if (c == column)
        {
            break;
        }
        left += grid.column_actual_width(c);
    }
    return left;
}

Point header_middle(const TableViewControl& grid, std::size_t column)
{
    return {header_left(grid, column) + grid.column_actual_width(column) * 0.5f, grid.bounds().top() + 16.0f};
}

void press(TableViewControl& grid, Point p)
{
    grid.handle_pointer({p, PointerButton::Left, PointerAction::Down});
}
void move(TableViewControl& grid, Point p)
{
    grid.handle_pointer({p, PointerButton::Left, PointerAction::Move});
}
void release(TableViewControl& grid, Point p)
{
    grid.handle_pointer({p, PointerButton::Left, PointerAction::Up});
}

KeyEvent move_key(Key key)
{
    KeyEvent e{key, KeyAction::Down};
    e.modifiers.ctrl  = true;
    e.modifiers.shift = true;
    return e;
}

// Where the header text `caption` is drawn, or unset.
std::optional<float> caption_left(const TableViewControl& grid, const std::string& caption)
{
    static const Theme theme = Theme::light();
    TestRenderer       r;
    grid.render(r, theme);
    std::optional<float> left;
    for (const auto& cmd : r.commands)
    {
        if (const auto* t = std::get_if<DrawTextRun>(&cmd); t != nullptr && t->text == caption)
        {
            left = t->bounds.left();
            break; // the header comes before the rows
        }
    }
    return left;
}
} // namespace

TEST_CASE("Template cells take Tab focus in the order their columns are shown", "[data-grid][reorder][template]")
{
    TableViewControl grid;
    fill(grid);
    grid.set_cell_factory([](std::size_t, std::size_t column) -> std::unique_ptr<Element>
                          { return column != 1 ? std::make_unique<CheckBoxControl>("") : nullptr; });
    REQUIRE(grid.move_column(2, 0));
    (void)lay_out(grid);

    std::vector<Element*> stops;
    grid.collect_focusables(stops);
    REQUIRE(stops.size() == 1 + 3 * 2);
    CHECK(stops[1] == grid.cell_element(0, 2)); // City, shown first
    CHECK(stops[2] == grid.cell_element(0, 0));
    CHECK(stops[3] == grid.cell_element(1, 2));

    grid.set_column_visible(2, false);
    (void)lay_out(grid);
    stops.clear();
    grid.collect_focusables(stops);
    CHECK(stops.size() == 1 + 3);
}

TEST_CASE("move_column shows a column elsewhere and every index stays the column's own", "[data-grid][reorder]")
{
    TableViewControl grid;
    fill(grid);
    std::size_t reordered = 0;
    grid.on_column_reordered([&](const TableViewColumnReorderedArgs&) { ++reordered; });
    REQUIRE(grid.column_order() == std::vector<std::size_t>{0, 1, 2});

    REQUIRE(grid.move_column(2, 0));
    REQUIRE(grid.column_order() == std::vector<std::size_t>{2, 0, 1});
    CHECK(grid.column_display_index(2) == 0);
    CHECK(grid.column_display_index(1) == 2);
    CHECK_FALSE(grid.move_column(2, 0));
    CHECK(reordered == 0); // only the user's moves raise it

    (void)lay_out(grid);
    CHECK(header_left(grid, 2) == grid.bounds().left() + 1.0f);
    CHECK(*caption_left(grid, "City") < *caption_left(grid, "Name"));
    // Sorting still names the column by its index in columns().
    grid.sort_by_column(2, TableViewSortDirection::Ascending);
    CHECK(grid.rows()[grid.row_at_position(0).value()][2] == "Arlington");

    grid.set_columns({{.header = "One"}, {.header = "Two"}});
    CHECK(grid.column_order() == std::vector<std::size_t>{0, 1});
}

TEST_CASE("Dragging a header moves its column, the headers it passes slide aside, and no sort happens",
          "[data-grid][reorder]")
{
    TableViewControl grid;
    fill(grid);
    grid.set_can_user_reorder_columns(true);
    (void)lay_out(grid);
    std::vector<TableViewColumnReorderedArgs> moves;
    grid.on_column_reordered([&](const TableViewColumnReorderedArgs& args) { moves.push_back(args); });

    const Point start = header_middle(grid, 0);
    press(grid, start);
    move(grid, {start.x + 2.0f, start.y}); // not yet a drag
    const float age_before = *caption_left(grid, "Age");

    // Into Age: Age slides left by Name's width, and Name follows the pointer.
    move(grid, {header_left(grid, 1) + 10.0f, start.y});
    grid.tick(1000ms);
    CHECK(*caption_left(grid, "Age") == age_before - 100.0f);
    CHECK(*caption_left(grid, "Name") > header_left(grid, 0) + 12.0f);

    release(grid, {header_left(grid, 1) + 10.0f, start.y});
    REQUIRE(grid.column_order() == std::vector<std::size_t>{1, 0, 2});
    REQUIRE(moves.size() == 1);
    CHECK(moves[0].column == 0);
    CHECK(moves[0].old_index == 0);
    CHECK(moves[0].new_index == 1);
    CHECK(grid.sort_column() == std::nullopt);

    // A short press and release is still a click that sorts.
    (void)lay_out(grid);
    const Point city = header_middle(grid, 2);
    press(grid, city);
    move(grid, {city.x + 3.0f, city.y});
    release(grid, {city.x + 3.0f, city.y});
    CHECK(grid.sort_column() == 2);
    CHECK(moves.size() == 1);
}

TEST_CASE("A drag past the last header puts the column last, and Escape puts it back", "[data-grid][reorder]")
{
    TableViewControl grid;
    fill(grid);
    grid.set_can_user_reorder_columns(true);
    (void)lay_out(grid);
    ui::testing::set_focused(grid, true);

    const Point start = header_middle(grid, 0);
    press(grid, start);
    move(grid, {390.0f, start.y});
    grid.handle_key({Key::Escape, KeyAction::Down});
    release(grid, {390.0f, start.y});
    CHECK(grid.column_order() == std::vector<std::size_t>{0, 1, 2});

    press(grid, start);
    move(grid, {390.0f, start.y});
    release(grid, {390.0f, start.y});
    CHECK(grid.column_order() == std::vector<std::size_t>{1, 2, 0});
}

TEST_CASE("Hiding a column ends a header drag in progress", "[data-grid][reorder]")
{
    TableViewControl grid;
    fill(grid);
    grid.set_can_user_reorder_columns(true);
    (void)lay_out(grid);
    std::vector<TableViewColumnReorderedArgs> moves;
    grid.on_column_reordered([&](const TableViewColumnReorderedArgs& args) { moves.push_back(args); });

    // The dragged column hidden: its header no longer follows the pointer.
    const Point start = header_middle(grid, 0);
    press(grid, start);
    move(grid, {390.0f, start.y});
    REQUIRE(caption_left(grid, "Name").has_value());
    grid.set_column_visible(0, false);
    (void)lay_out(grid);
    CHECK_FALSE(caption_left(grid, "Name").has_value());
    release(grid, {390.0f, start.y});
    CHECK(grid.column_order() == std::vector<std::size_t>{0, 1, 2});
    CHECK(moves.empty());

    // Another column hidden: the dragged header goes back to its place.
    grid.set_column_visible(0, true);
    (void)lay_out(grid);
    const float home = *caption_left(grid, "Name");
    press(grid, start);
    move(grid, {390.0f, start.y});
    REQUIRE(*caption_left(grid, "Name") > home);
    grid.set_column_visible(1, false);
    (void)lay_out(grid);
    CHECK(*caption_left(grid, "Name") == home);
    release(grid, {390.0f, start.y});
    CHECK(grid.column_order() == std::vector<std::size_t>{0, 1, 2});
    CHECK(moves.empty());
}

TEST_CASE("A column moves only within its band, among the shown columns", "[data-grid][reorder]")
{
    TableViewControl grid;
    grid.set_columns({{.header = "Id", .width = 60.0f, .frozen = true},
                      {.header = "Name", .width = 100.0f},
                      {.header = "Hidden", .width = 50.0f, .visible = false},
                      {.header = "City", .width = 100.0f},
                      {.header = "Total", .width = 80.0f, .frozen_trailing = true}});
    grid.set_rows({{"1", "Ada", "-", "London", "3"}});
    grid.set_can_user_reorder_columns(true);
    (void)lay_out(grid, 500.0f);

    // Name cannot go before the frozen Id, nor after the trailing Total.
    Point name = header_middle(grid, 1);
    press(grid, name);
    move(grid, {header_left(grid, 0) + 2.0f, name.y});
    release(grid, {header_left(grid, 0) + 2.0f, name.y});
    CHECK(grid.column_order() == std::vector<std::size_t>{0, 1, 2, 3, 4});

    press(grid, name);
    move(grid, {490.0f, name.y});
    release(grid, {490.0f, name.y});
    CHECK(grid.column_order() == std::vector<std::size_t>{0, 2, 3, 1, 4}); // after City, the hidden one skipped

    // The lone frozen column has nowhere to go, so its header is a plain click.
    (void)lay_out(grid, 500.0f);
    const Point id = header_middle(grid, 0);
    press(grid, id);
    move(grid, {id.x + 80.0f, id.y});
    release(grid, {id.x + 80.0f, id.y});
    CHECK(grid.column_order() == std::vector<std::size_t>{0, 2, 3, 1, 4});
}

TEST_CASE("Ctrl+Shift+Left and Right move the column the keyboard is on", "[data-grid][reorder][focus]")
{
    TableViewControl grid;
    fill(grid);
    grid.set_can_user_sort_columns(false);
    grid.set_can_user_resize_columns(false);
    grid.set_selected_row(0);
    (void)lay_out(grid);
    ui::testing::set_focused(grid, true);
    std::vector<TableViewColumnReorderedArgs> moves;
    grid.on_column_reordered([&](const TableViewColumnReorderedArgs& args) { moves.push_back(args); });

    // Nothing to do on a header: the keyboard stays on the rows.
    grid.handle_key({Key::ArrowUp, KeyAction::Down});
    CHECK(grid.header_cursor() == std::nullopt);

    grid.set_can_user_reorder_columns(true); // a header that moves is a stop
    grid.handle_key({Key::ArrowUp, KeyAction::Down});
    REQUIRE(grid.header_cursor() == 0);
    grid.handle_key(move_key(Key::ArrowLeft)); // already first
    CHECK(moves.empty());
    grid.handle_key(move_key(Key::ArrowRight));
    CHECK(grid.column_order() == std::vector<std::size_t>{1, 0, 2});
    CHECK(grid.header_cursor() == 0); // the keyboard stays on the moved column
    grid.handle_key(move_key(Key::ArrowRight));
    CHECK(grid.column_order() == std::vector<std::size_t>{1, 2, 0});
    grid.handle_key(move_key(Key::ArrowRight)); // already last
    REQUIRE(moves.size() == 2);
    CHECK(moves[1].old_index == 1);
    CHECK(moves[1].new_index == 2);

    // Left and Right walk the headers as they are shown.
    grid.handle_key({Key::ArrowLeft, KeyAction::Down});
    CHECK(grid.header_cursor() == 2);
    grid.handle_key({Key::Home, KeyAction::Down});
    CHECK(grid.header_cursor() == 1);
}

TEST_CASE("Moving columns is off by default, and a movable header says how to move it",
          "[data-grid][reorder][automation]")
{
    TableViewControl grid;
    fill(grid);
    (void)lay_out(grid);
    const Point start = header_middle(grid, 0);
    press(grid, start);
    move(grid, {390.0f, start.y});
    release(grid, {390.0f, start.y});
    CHECK(grid.column_order() == std::vector<std::size_t>{0, 1, 2});

    const auto header_help = [&]
    {
        std::vector<Element*> children;
        grid.automation_children(children);
        std::vector<Element*> items;
        children.front()->automation_children(items);
        return items.front()->automation_help_text();
    };
    CHECK(header_help().empty());
    grid.set_can_user_reorder_columns(true);
    CHECK(header_help() == strings().table_view.move_column_help);

    grid.move_column(0, 2);
    std::vector<Element*> children;
    grid.automation_children(children);
    std::vector<Element*> items;
    children.front()->automation_children(items);
    CHECK(items.front()->automation_name() == "Age"); // the headers in the order they show
}

TEST_CASE("The TableView spec turns column moves on and reports them", "[data-grid][reorder][spec]")
{
    struct Row
    {
        std::string name;
        std::string city;
    };
    Property<bool>                  can{false};
    std::vector<std::size_t>        moved;
    ui::Control<ui::TableView<Row>> table;
    std::unique_ptr<Element>        node = ui::build(ui::TableView<Row>{
        .items                    = std::vector<Row>{{"Ada", "London"}},
        .columns                  = {{.header = "Name", .text = [](const Row& r) { return r.name; }},
                                     {.header = "City", .text = [](const Row& r) { return r.city; }}},
        .can_user_reorder_columns = ui::bind(can),
        .on_column_reordered      = [&](const TableViewColumnReorderedArgs& args) { moved.push_back(args.column); },
        .control                  = table,
    });
    CHECK_FALSE(table->can_user_reorder_columns());
    can = true;
    REQUIRE(table->can_user_reorder_columns());

    (void)lay_out(*table);
    ui::testing::set_focused(*table, true);
    table->handle_key({Key::ArrowDown, KeyAction::Down}); // onto the row, then up onto the headers
    table->handle_key({Key::ArrowUp, KeyAction::Down});
    REQUIRE(table->header_cursor() == 0);
    table->handle_key(move_key(Key::ArrowRight));
    CHECK(moved == std::vector<std::size_t>{0});
    CHECK(table->column_order() == std::vector<std::size_t>{1, 0});
}

TEST_CASE("A column the keyboard moves or widens scrolls into view at its new place", "[data-grid][reorder][focus]")
{
    TableViewControl grid;
    fill(grid); // 100 + 100 + 140 wide
    grid.set_can_user_reorder_columns(true);
    grid.set_selected_row(0);
    const Rect inner = lay_out(grid, 150.0f);
    ui::testing::set_focused(grid, true);
    grid.handle_key({Key::ArrowUp, KeyAction::Down});
    REQUIRE(grid.header_cursor() == 0);
    REQUIRE(grid.horizontal_offset() == 0.0f);

    // Name moves to 100..200, past the right edge.
    grid.handle_key(move_key(Key::ArrowRight));
    REQUIRE(grid.column_order() == std::vector<std::size_t>{1, 0, 2});
    CHECK(grid.horizontal_offset() == 200.0f - inner.width);

    // City, the last column, grows past what the view showed of it.
    grid.handle_key({Key::End, KeyAction::Down});
    REQUIRE(grid.header_cursor() == 2);
    CHECK(grid.horizontal_offset() == 340.0f - inner.width);
    KeyEvent widen{Key::ArrowRight, KeyAction::Down};
    widen.modifiers.alt = true;
    grid.handle_key(widen);
    REQUIRE(grid.column_actual_width(2) > 140.0f);
    CHECK(grid.horizontal_offset() == 200.0f + grid.column_actual_width(2) - inner.width);
}

TEST_CASE("Disabling the table ends a header drag in progress", "[data-grid][reorder]")
{
    TableViewControl grid;
    fill(grid);
    grid.set_can_user_reorder_columns(true);
    (void)lay_out(grid);
    std::vector<TableViewColumnReorderedArgs> moves;
    grid.on_column_reordered([&](const TableViewColumnReorderedArgs& args) { moves.push_back(args); });

    const float home  = *caption_left(grid, "Name");
    const Point start = header_middle(grid, 0);
    press(grid, start);
    move(grid, {390.0f, start.y});
    REQUIRE(*caption_left(grid, "Name") > home);
    grid.set_enabled(false);
    CHECK(*caption_left(grid, "Name") == home); // the header is back in its place
    grid.set_enabled(true);
    release(grid, {390.0f, start.y});
    CHECK(grid.column_order() == std::vector<std::size_t>{0, 1, 2});
    CHECK(moves.empty());
}
