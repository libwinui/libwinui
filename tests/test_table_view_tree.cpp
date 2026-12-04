// SPDX-License-Identifier: MIT
#include "winui/core/Geometry.hpp"
#include "winui/core/Input.hpp"
#include "winui/core/ObservableVector.hpp"
#include "winui/core/Property.hpp"
#include "winui/render/Renderer.hpp"
#include "winui/render/Text.hpp"
#include "winui/testing/ElementAccess.hpp"
#include "winui/testing/HeadlessUI.hpp"
#include "winui/testing/TestRenderer.hpp"
#include "winui/ui/Automation.hpp"
#include "winui/ui/AutomationTree.hpp"
#include "winui/ui/Element.hpp"
#include "winui/ui/collections/TableView.hpp"
#include "winui/ui/spec/Control.hpp"
#include "winui/ui/spec/Spec.hpp"
#include "winui/ui/text/Text.hpp"
#include "winui/ui/themes/Theme.hpp"
#include "winui/ui/themes/ThemeSource.hpp"

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <cstddef>

using namespace ui;
using namespace ui::testing;

namespace
{
// Documents > {Projects > {Roadmap, Budget}, Notes}, Pictures > {Beach}, Readme.
void fill_tree(TableViewControl& grid)
{
    grid.set_columns({{.header = "Name", .width = 200.0f}, {.header = "Kind", .width = 100.0f}});
    grid.set_rows({{"Documents", "Folder"},
                   {"Projects", "Folder"},
                   {"Roadmap", "Document"},
                   {"Budget", "Spreadsheet"},
                   {"Notes", "Text"},
                   {"Pictures", "Folder"},
                   {"Beach", "Image"},
                   {"Readme", "Markdown"}});
    grid.set_row_parents({"1", "2", "3", "4", "5", "6", "7", "8"}, {"", "1", "2", "2", "1", "", "6", ""});
}

std::vector<std::string> shown(const TableViewControl& grid)
{
    std::vector<std::string> names;
    for (std::size_t p = 0; p < grid.position_count(); ++p)
    {
        if (const auto row = grid.row_at_position(p))
        {
            names.push_back(grid.rows()[*row][0]);
        }
        else
        {
            names.push_back("#" + grid.group_key(grid.group_at_position(p).value()));
        }
    }
    return names;
}

Rect lay_out(TableViewControl& grid, float width = 400.0f, float height = 400.0f)
{
    static HeadlessTextMeasurer m;
    static const Theme          theme = Theme::light();
    (void)grid.measure({width, height}, m, theme);
    grid.arrange({0, 0, width, height});
    return grid.bounds().inset(Thickness{1.0f});
}

TestRenderer render(const TableViewControl& grid)
{
    static const Theme theme = Theme::light();
    TestRenderer       r;
    grid.render(r, theme);
    return r;
}

// Where the text `text` is drawn, or unset.
std::optional<Rect> text_at(const TestRenderer& r, const std::string& text)
{
    for (const auto& cmd : r.commands)
    {
        if (const auto* t = std::get_if<DrawTextRun>(&cmd); t != nullptr && t->text == text)
        {
            return t->bounds;
        }
    }
    return std::nullopt;
}

int chevrons(const TestRenderer& r)
{
    static const Theme theme = Theme::light();
    int                count = 0;
    for (const auto& cmd : r.commands)
    {
        if (const auto* t = std::get_if<DrawTextRun>(&cmd); t != nullptr && t->style.font_family == theme.icon_font_family)
        {
            ++count;
        }
    }
    return count;
}

Point row_point(const Rect& inner, std::size_t position, float x)
{
    return {inner.left() + x, inner.top() + 32.0f + (static_cast<float>(position) + 0.5f) * 32.0f};
}

void click(TableViewControl& grid, Point p)
{
    grid.handle_pointer({p, PointerButton::Left, PointerAction::Down});
    grid.handle_pointer({p, PointerButton::Left, PointerAction::Up});
}

KeyEvent key(Key k)
{
    return {k, KeyAction::Down};
}
} // namespace

TEST_CASE("Parent keys arrange the rows as a tree that starts collapsed", "[data-grid][tree]")
{
    TableViewControl grid;
    fill_tree(grid);
    REQUIRE(grid.is_hierarchical());
    CHECK(shown(grid) == std::vector<std::string>{"Documents", "Pictures", "Readme"});
    CHECK(grid.row_depth(2) == 2);
    CHECK(grid.parent_of_row(2) == 1);
    CHECK(grid.parent_of_row(0) == std::nullopt);
    CHECK(grid.row_has_children(0));
    CHECK_FALSE(grid.row_has_children(7));
    CHECK_FALSE(grid.is_row_expanded(0));

    grid.set_row_expanded(0, true);
    CHECK(shown(grid) == std::vector<std::string>{"Documents", "Projects", "Notes", "Pictures", "Readme"});
    grid.expand_all_rows();
    CHECK(
        shown(grid) ==
        std::vector<std::string>{"Documents", "Projects", "Roadmap", "Budget", "Notes", "Pictures", "Beach", "Readme"});

    // A sort orders the children of each row among themselves.
    grid.sort_by_column(0, TableViewSortDirection::Ascending);
    CHECK(
        shown(grid) ==
        std::vector<std::string>{"Documents", "Notes", "Projects", "Budget", "Roadmap", "Pictures", "Beach", "Readme"});

    grid.collapse_all_rows();
    CHECK(shown(grid) == std::vector<std::string>{"Documents", "Pictures", "Readme"});

    grid.set_hierarchy_enabled(false);
    CHECK_FALSE(grid.is_hierarchical());
    CHECK(grid.position_count() == 8);
    CHECK(grid.row_depth(2) == 0);
    grid.set_hierarchy_enabled(true);
    CHECK(grid.position_count() == 3);
}

TEST_CASE("A missing parent or a loop makes a top-level row, and expansion follows the key", "[data-grid][tree]")
{
    TableViewControl grid;
    grid.set_columns({{.header = "Name"}});
    grid.set_rows({{"a"}, {"b"}, {"c"}, {"d"}});
    grid.set_row_parents({"a", "b", "c", "d"}, {"b", "a", "x", "c"});
    // a and b point at each other: a comes back to itself first, so it is the top of the loop.
    CHECK(grid.parent_of_row(0) == std::nullopt);
    CHECK(grid.parent_of_row(1) == 0);
    CHECK(grid.parent_of_row(2) == std::nullopt);
    CHECK(grid.parent_of_row(3) == 2);

    grid.set_row_expanded(2, true);
    // New rows with the same keys keep the expansion.
    grid.set_rows({{"c"}, {"d"}, {"a"}, {"b"}});
    grid.set_row_parents({"c", "d", "a", "b"}, {"", "c", "", "a"});
    CHECK(grid.is_row_expanded(0));
    CHECK_FALSE(grid.is_row_expanded(2));
}

TEST_CASE("A tree row is indented, shows a chevron, and a click on it toggles without selecting",
          "[data-grid][tree][render]")
{
    TableViewControl grid;
    fill_tree(grid);
    grid.set_row_expanded(0, true);
    const Rect inner = lay_out(grid);

    TestRenderer r = render(grid);
    CHECK(chevrons(r) == 3); // Documents, Projects, Pictures
    const Rect documents = text_at(r, "Documents").value();
    const Rect projects  = text_at(r, "Projects").value();
    const Rect readme    = text_at(r, "Readme").value();
    CHECK(documents.left() == inner.left() + 12.0f + 24.0f); // the cell padding past the chevron's gutter
    CHECK(projects.left() == documents.left() + 16.0f);
    CHECK(readme.left() == documents.left()); // a leaf keeps the gutter, so siblings line up

    // The chevron of Projects, at its indent.
    click(grid, row_point(inner, 1, 16.0f + 12.0f));
    CHECK(grid.is_row_expanded(1));
    CHECK(grid.selected_row() == std::nullopt);
    // A click on the text selects.
    click(grid, row_point(inner, 0, 100.0f));
    CHECK(grid.selected_row() == 0);
    CHECK(grid.is_row_expanded(0));
}

TEST_CASE("A chevron pushed past a narrow lead column takes no clicks in the next column", "[data-grid][tree]")
{
    TableViewControl grid;
    grid.set_columns({{.header = "Name", .width = 40.0f}, {.header = "Kind", .width = 200.0f}});
    grid.set_rows({{"a", "1"}, {"b", "2"}, {"c", "3"}, {"d", "4"}, {"e", "5"}});
    grid.set_row_parents({"a", "b", "c", "d", "e"}, {"", "a", "b", "c", "d"});
    grid.expand_all_rows();
    const Rect inner = lay_out(grid);
    REQUIRE(grid.is_row_expanded(3));

    // d sits three steps in, so its chevron's gutter starts at 48, past the 40 DIP Name column.
    click(grid, row_point(inner, 3, 48.0f + 12.0f));
    CHECK(grid.is_row_expanded(3));
    CHECK(grid.selected_row() == 3); // a press in the Kind cell
}

TEST_CASE("A tree row's template cell and editor start past its indent and chevron", "[data-grid][tree][template][edit]")
{
    TableViewControl grid;
    fill_tree(grid);
    grid.set_row_expanded(0, true); // Projects, one level deep
    grid.set_cell_factory([](std::size_t, std::size_t column) -> std::unique_ptr<Element>
                          { return column == 0 ? std::make_unique<TextControl>("cell") : nullptr; });

    // A theme that gives a template cell the whole cell still keeps the indent and chevron clear.
    static HeadlessTextMeasurer m;
    const Theme                 luna = resolve_theme(ThemeRequest{.variant = ThemeVariant::Luna}, OsThemeSnapshot{});
    (void)grid.measure({400.0f, 400.0f}, m, luna);
    grid.arrange({0, 0, 400.0f, 400.0f});
    const Rect inner = grid.bounds().inset(Thickness{1.0f});
    REQUIRE(grid.cell_element(1, 0) != nullptr);
    CHECK(grid.cell_element(1, 0)->bounds().left() == inner.left() + 16.0f + 24.0f);
    CHECK(grid.cell_element(1, 0)->bounds().width == 200.0f - 16.0f - 24.0f);
    CHECK(grid.cell_element(0, 0)->bounds().left() == inner.left() + 24.0f);

    // The editor opens past them too, in every theme.
    grid.set_cell_factory({});
    grid.set_read_only(false);
    (void)lay_out(grid);
    ui::testing::set_focused(grid, true);
    grid.set_selected_row(1);
    grid.set_current_column(0);
    grid.handle_key(key(Key::F2));
    REQUIRE(grid.is_editing());
    (void)lay_out(grid);
    CHECK(grid.editor()->bounds().left() == inner.left() + 16.0f + 24.0f);
    CHECK(grid.editor()->bounds().width == 200.0f - 16.0f - 24.0f);
}

TEST_CASE("Right expands, Left collapses then goes to the parent, and * expands everything", "[data-grid][tree][input]")
{
    TableViewControl grid;
    fill_tree(grid);
    (void)lay_out(grid);
    ui::testing::set_focused(grid, true);
    grid.set_selected_row(0);

    grid.handle_key(key(Key::ArrowRight));
    CHECK(grid.is_row_expanded(0));
    grid.handle_key(key(Key::ArrowDown)); // Projects
    CHECK(grid.selected_row() == 1);
    grid.handle_key(key(Key::ArrowLeft)); // collapsed: up to Documents
    CHECK(grid.selected_row() == 0);
    grid.handle_key(key(Key::ArrowLeft));
    CHECK_FALSE(grid.is_row_expanded(0));
    grid.handle_key(key(Key::ArrowLeft)); // a collapsed top-level row stays
    CHECK(grid.selected_row() == 0);

    grid.handle_key(key(Key::Multiply));
    CHECK(grid.is_row_expanded(0));
    CHECK(grid.is_row_expanded(1));
    CHECK_FALSE(grid.is_row_expanded(5));

    // Collapsing the row above the keyboard's moves the keyboard up to it.
    grid.handle_key(key(Key::ArrowDown));
    grid.handle_key(key(Key::ArrowDown)); // Roadmap
    CHECK(grid.selected_row() == 2);
    grid.set_row_expanded(0, false);
    grid.handle_key(key(Key::ArrowDown));
    CHECK(grid.selected_row() == 5); // Pictures, the row after Documents
}

TEST_CASE("In an editable tree Left and Right work the tree on the first column and move the column elsewhere",
          "[data-grid][tree][input][edit]")
{
    TableViewControl grid;
    fill_tree(grid);
    grid.set_read_only(false);
    (void)lay_out(grid);
    ui::testing::set_focused(grid, true);
    grid.set_selected_row(0);
    grid.set_current_column(0);

    grid.handle_key(key(Key::ArrowRight)); // the first column: expands Documents
    CHECK(grid.is_row_expanded(0));
    CHECK(grid.current_column() == 0);
    grid.handle_key(key(Key::ArrowRight)); // nothing more to expand: on to Kind
    CHECK(grid.current_column() == 1);
    grid.handle_key(key(Key::ArrowLeft)); // Kind is no tree column: back to Name
    CHECK(grid.current_column() == 0);
    CHECK(grid.is_row_expanded(0));
    grid.handle_key(key(Key::ArrowLeft)); // on Name again: collapses
    CHECK_FALSE(grid.is_row_expanded(0));

    // Moving the column first from a collapsed parent row.
    grid.set_current_column(1);
    grid.handle_key(key(Key::ArrowLeft));
    CHECK(grid.current_column() == 0);
    CHECK_FALSE(grid.is_row_expanded(0));
}

TEST_CASE("A tree row with children expands and collapses through automation", "[data-grid][tree][automation]")
{
    TableViewControl grid;
    fill_tree(grid);
    (void)lay_out(grid);
    std::vector<Element*> children;
    grid.automation_children(children);
    REQUIRE(children.size() >= 4); // the header, then the rows
    Element*                documents = children[1];
    Element*                readme    = children[3];
    ExpandCollapseProvider* expand    = ui::automation_providers(*documents).expand_collapse;
    REQUIRE(expand != nullptr);
    CHECK(ui::automation_providers(*readme).expand_collapse == nullptr);
    CHECK_FALSE(expand->expanded_state());
    CHECK(expand->set_expanded_state(true));
    CHECK(grid.is_row_expanded(0));
}

TEST_CASE("A filter shows the rows it passes, with their parents expanded, and drops hidden rows from the selection",
          "[data-grid][filter]")
{
    TableViewControl grid;
    grid.set_columns({{.header = "Name"}, {.header = "Value"}});
    grid.set_rows({{"a", "10"}, {"b", "60"}, {"c", "70"}, {"d", "20"}});
    grid.set_selection_mode(SelectionMode::Multiple);
    grid.set_selected_rows({0, 1});
    std::size_t changes = 0;
    grid.on_selection_changed([&](std::optional<std::size_t>) { ++changes; });

    grid.set_row_filter([&grid](std::size_t row) { return std::stoi(grid.rows()[row][1]) >= 50; });
    CHECK(shown(grid) == std::vector<std::string>{"b", "c"});
    CHECK(grid.shown_row_count() == 2);
    CHECK_FALSE(grid.row_shown_by_filter(0));
    CHECK(grid.selected_rows() == std::vector<std::size_t>{1});
    CHECK(changes == 1);

    grid.set_filter_enabled(false);
    CHECK(grid.position_count() == 4);
    grid.set_filter_enabled(true);
    CHECK(grid.position_count() == 2);

    // A group with no row left has no header.
    grid.set_group_keys({"Low", "High", "High", "Low"});
    CHECK(shown(grid) == std::vector<std::string>{"#High", "b", "c"});
    CHECK(grid.group_size(0) == 2);

    // In a tree the rows above a match show, expanded.
    grid.set_group_keys({});
    grid.set_row_parents({"a", "b", "c", "d"}, {"", "", "", "a"});
    grid.set_row_filter([&grid](std::size_t row) { return grid.rows()[row][0] == "d"; });
    CHECK(shown(grid) == std::vector<std::string>{"a", "d"});
    CHECK(grid.is_row_expanded(0));
    grid.set_row_expanded(0, false); // the user may still collapse it
    CHECK(shown(grid) == std::vector<std::string>{"a"});
    grid.set_row_filter({});
    CHECK(grid.position_count() == 3); // a collapsed again, as it was
}

TEST_CASE("The empty content shows while the filter passes no row", "[data-grid][filter]")
{
    TableViewControl grid;
    grid.set_columns({{.header = "Name"}});
    grid.set_rows({{"a"}});
    grid.set_empty_content(std::make_unique<TextControl>("Nothing"));
    bool pass = true;
    grid.set_row_filter([&pass](std::size_t) { return pass; });
    (void)lay_out(grid);
    CHECK_FALSE(text_at(render(grid), "Nothing"));
    pass = false;
    grid.refresh_filter();
    (void)lay_out(grid);
    CHECK(text_at(render(grid), "Nothing"));
}

namespace
{
struct Node
{
    int         id     = 0;
    int         parent = 0; // 0 for none
    std::string name;
    int         value                                = 0;
    friend bool operator==(const Node&, const Node&) = default;
};

ui::TableColumn<Node> name_column()
{
    return {.header = "Name", .text = [](const Node& n) { return n.name; }};
}
ui::TableColumn<Node> value_column()
{
    return {.header  = "Value",
            .text    = [](const Node& n) { return std::to_string(n.value); },
            .compare = [](const Node& a, const Node& b) { return a.value <=> b.value; }};
}
} // namespace

TEST_CASE("The TableView spec builds a tree from row_key and parent_key, filters and opens sorted",
          "[data-grid][tree][spec]")
{
    ObservableVector<Node>           items{Node{1, 0, "Alpha", 72},
                                           Node{2, 1, "Alpha 1", 45},
                                           Node{3, 1, "Alpha 2", 88},
                                           Node{4, 0, "Bravo", 31},
                                           Node{5, 4, "Bravo 1", 60}};
    Property<bool>                   filtered{false};
    Property<bool>                   nested{true};
    ui::Control<ui::TableView<Node>> table;
    std::unique_ptr<Element>         node = ui::build(ui::TableView<Node>{
        .items             = items,
        .columns           = {name_column(), value_column()},
        .sort_column       = std::size_t{1},
        .sort_direction    = TableViewSortDirection::Descending,
        .live_shaping      = true,
        .filter            = [](const Node& n) { return n.value >= 50; },
        .filter_enabled    = ui::bind(filtered),
        .row_key           = [](const Node& n) { return std::to_string(n.id); },
        .parent_key        = [](const Node& n) { return n.parent == 0 ? std::string{} : std::to_string(n.parent); },
        .hierarchy_enabled = ui::bind(nested),
        .control           = table,
    });
    CHECK(table->sort_column() == 1);
    table->expand_all_rows();
    CHECK(shown(*table) == std::vector<std::string>{"Alpha", "Alpha 2", "Alpha 1", "Bravo", "Bravo 1"});

    filtered = true; // Bravo stays for Bravo 1
    CHECK(shown(*table) == std::vector<std::string>{"Alpha", "Alpha 2", "Bravo", "Bravo 1"});

    // A live change is filtered and sorted again.
    items.replace(1, Node{2, 1, "Alpha 1", 95});
    CHECK(shown(*table) == std::vector<std::string>{"Alpha", "Alpha 1", "Alpha 2", "Bravo", "Bravo 1"});
    items.replace(4, Node{5, 4, "Bravo 1", 5});
    CHECK(shown(*table) == std::vector<std::string>{"Alpha", "Alpha 1", "Alpha 2"});

    // A changed parent moves the row in the tree.
    items.replace(4, Node{5, 1, "Bravo 1", 55});
    CHECK(table->parent_of_row(4) == 0);

    nested   = false;
    filtered = false;
    CHECK(shown(*table) == std::vector<std::string>{"Alpha 1", "Alpha 2", "Alpha", "Bravo 1", "Bravo"});
}

TEST_CASE("A cell edit moves its row in a TableView tree over a copied source", "[data-grid][tree][spec][edit]")
{
    Property<std::vector<Node>> items{
        std::vector<Node>{Node{1, 0, "Alpha"}, Node{2, 1, "Alpha 1"}, Node{3, 0, "Bravo"}}};
    ui::Control<ui::TableView<Node>> table;
    std::unique_ptr<Element>         node = ui::build(ui::TableView<Node>{
        .items = ui::bind(items),
        .columns = {name_column(), {.header = "Parent", .text = [](const Node& n) { return std::to_string(n.parent); }}},
        .read_only    = false,
        .live_shaping = true,
        .row_key      = [](const Node& n) { return std::to_string(n.id); },
        .parent_key   = [](const Node& n) { return n.parent == 0 ? std::string{} : std::to_string(n.parent); },
        .on_cell_edited =
            [](const TableViewCellEditedArgs<Node>& args)
        {
            if (args.column == 1)
            {
                args.item.parent = std::stoi(args.text);
            }
            return ui::Proceed;
        },
        .control = table,
    });
    (void)lay_out(*table);
    ui::testing::set_focused(*table, true);
    REQUIRE(table->parent_of_row(1) == 0);
    table->expand_all_rows();
    table->set_selected_row(1); // Alpha 1, under Alpha
    table->set_current_column(1);
    table->handle_key(key(Key::F2));
    REQUIRE(table->is_editing());
    table->handle_text("3");
    table->handle_key(key(Key::Enter));
    CHECK_FALSE(table->is_editing());
    CHECK(table->parent_of_row(1) == 2); // now under Bravo
    CHECK(items.get()[1].parent == 3);
}

TEST_CASE("An item inserted into a TableView tree keeps the keyboard on its row", "[data-grid][tree][spec]")
{
    ObservableVector<Node>           items{Node{1, 0, "Alpha"}, Node{2, 1, "Alpha 1"}, Node{3, 0, "Bravo"}};
    ui::Control<ui::TableView<Node>> table;
    std::unique_ptr<Element>         node = ui::build(ui::TableView<Node>{
        .items          = items,
        .columns        = {name_column()},
        .selection_mode = SelectionMode::Multiple,
        .row_key        = [](const Node& n) { return std::to_string(n.id); },
        .parent_key     = [](const Node& n) { return n.parent == 0 ? std::string{} : std::to_string(n.parent); },
        .control        = table,
    });
    (void)lay_out(*table);
    ui::testing::set_focused(*table, true);
    REQUIRE(shown(*table) == std::vector<std::string>{"Alpha", "Bravo"}); // Alpha starts collapsed
    table->set_selected_rows({2});                                        // the keyboard on Bravo
    table->set_selected_rows({});

    // The new keys belong to the new rows: read against the old ones, Bravo's index would name
    // the hidden Alpha 1 and send the keyboard up to Alpha.
    (void)items.insert(0, Node{4, 0, "Charlie"});
    table->handle_key(key(Key::Space)); // selects the keyboard's row
    CHECK(table->selected_rows() == std::vector<std::size_t>{3});
}

TEST_CASE("An edit that moves its row under a collapsed parent runs on_cell_edited once",
          "[data-grid][tree][edit][spec]")
{
    ObservableVector<Node>           items{Node{1, 0, "Alpha"}, Node{2, 1, "Alpha 1"}, Node{3, 0, "Bravo"}};
    int                              edits = 0;
    ui::Control<ui::TableView<Node>> table;
    std::unique_ptr<Element>         node = ui::build(ui::TableView<Node>{
        .items = items,
        .columns = {name_column(), {.header = "Parent", .text = [](const Node& n) { return std::to_string(n.parent); }}},
        .read_only  = false,
        .row_key    = [](const Node& n) { return std::to_string(n.id); },
        .parent_key = [](const Node& n) { return n.parent == 0 ? std::string{} : std::to_string(n.parent); },
        .on_cell_edited =
            [&edits](const TableViewCellEditedArgs<Node>& args)
        {
            ++edits;
            args.item.parent = std::stoi(args.text);
            return ui::Proceed;
        },
        .control = table,
    });
    (void)lay_out(*table);
    ui::testing::set_focused(*table, true);
    REQUIRE(shown(*table) == std::vector<std::string>{"Alpha", "Bravo"}); // Alpha starts collapsed
    table->set_selected_rows({2});
    table->set_current_column(1);
    table->handle_key(key(Key::F2));
    REQUIRE(table->is_editing());
    table->handle_text("1");
    table->handle_key(key(Key::Enter));

    // Bravo moves under the collapsed Alpha and the edit closes there, asked about once.
    CHECK(edits == 1);
    CHECK_FALSE(table->is_editing());
    CHECK(items[2].parent == 1);
    CHECK(table->parent_of_row(2) == 0);
    CHECK(shown(*table) == std::vector<std::string>{"Alpha"});
}

TEST_CASE("New parent keys or turning the tree on close an edit whose row they hide", "[data-grid][tree][edit]")
{
    TableViewControl grid;
    fill_tree(grid);
    grid.set_read_only(false);
    (void)lay_out(grid);
    ui::testing::set_focused(grid, true);
    const auto edit = [&grid](std::size_t row, const char* text)
    {
        grid.set_selected_row(row);
        grid.set_current_column(1);
        grid.handle_key(key(Key::F2));
        REQUIRE(grid.is_editing());
        grid.handle_text(text);
    };

    // Readme moves under the collapsed Documents: the edit closes and keeps its text.
    edit(7, "Notes");
    grid.set_row_parents({"1", "2", "3", "4", "5", "6", "7", "8"}, {"", "1", "2", "2", "1", "", "6", "1"});
    CHECK_FALSE(grid.is_editing());
    CHECK(grid.rows()[7][1] == "Notes");

    // Beach shows while the rows are flat and hides under Pictures when the tree comes back.
    grid.set_hierarchy_enabled(false);
    edit(6, "Photo");
    grid.set_hierarchy_enabled(true);
    CHECK_FALSE(grid.is_editing());
    CHECK(grid.rows()[6][1] == "Photo");
}

TEST_CASE("A row the filter hides is never selected", "[data-grid][filter]")
{
    TableViewControl grid;
    grid.set_columns({{.header = "Name", .width = 100.0f}});
    grid.set_rows({{"a"}, {"b"}, {"c"}});
    grid.set_selection_mode(SelectionMode::Multiple);
    grid.set_row_filter([](std::size_t row) { return row != 1; });
    int changes = 0;
    grid.on_selection_changed([&changes](std::optional<std::size_t>) { ++changes; });

    grid.set_selected_rows({1, 2});
    CHECK(grid.selected_rows() == std::vector<std::size_t>{2});
    grid.set_selected_row(1); // clears the selection
    CHECK(grid.selected_rows().empty());
    CHECK(changes == 2);
    grid.set_selected_rows({1});
    CHECK(grid.selected_rows().empty());
    CHECK(changes == 2);
}

TEST_CASE("A parent the filter showed only for a row under it leaves the selection with the tree",
          "[data-grid][tree][filter]")
{
    TableViewControl grid;
    fill_tree(grid);
    grid.set_selection_mode(SelectionMode::Multiple);
    grid.set_row_filter([](std::size_t row) { return row == 6; }); // Beach, under Pictures
    grid.set_selected_rows({5, 6});
    REQUIRE(grid.selected_rows() == std::vector<std::size_t>{5, 6});
    int changes = 0;
    grid.on_selection_changed([&changes](std::optional<std::size_t>) { ++changes; });

    // Flat rows have no parent to show: Pictures hides and leaves the selection.
    grid.set_hierarchy_enabled(false);
    CHECK_FALSE(grid.row_shown_by_filter(5));
    CHECK(grid.selected_rows() == std::vector<std::size_t>{6});
    CHECK(changes == 1);

    // The same when new parent keys make Beach a top-level row.
    grid.set_hierarchy_enabled(true);
    grid.set_selected_rows({5, 6});
    REQUIRE(grid.selected_rows() == std::vector<std::size_t>{5, 6});
    grid.set_row_parents({"1", "2", "3", "4", "5", "6", "7", "8"}, {"", "1", "2", "2", "1", "", "", ""});
    CHECK_FALSE(grid.row_shown_by_filter(5));
    CHECK(grid.selected_rows() == std::vector<std::size_t>{6});
    CHECK(changes == 3);
}
