// SPDX-License-Identifier: MIT
#include "winui/core/Geometry.hpp"
#include "winui/core/Input.hpp"
#include "winui/testing/HeadlessUI.hpp"
#include "winui/testing/TestAutomationEvents.hpp"
#include "winui/testing/WindowSeams.hpp"
#include "winui/ui/Automation.hpp"
#include "winui/ui/AutomationTree.hpp"
#include "winui/ui/Element.hpp"
#include "winui/ui/Window.hpp"
#include "winui/ui/collections/TableView.hpp"
#include "winui/ui/collections/TreeView.hpp"
#include "winui/ui/input/Button.hpp"
#include "winui/ui/input/CheckBox.hpp"
#include "winui/ui/input/ComboBox.hpp"
#include "winui/ui/menus/MenuBar.hpp"
#include "winui/ui/navigation/NavigationShell.hpp"
#include "winui/ui/navigation/Tabs.hpp"
#include "winui/ui/panels/Stack.hpp"
#include "winui/ui/text/Inlines.hpp"
#include "winui/ui/text/RichText.hpp"
#include "winui/ui/text/Text.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace ui;
using namespace ui::testing;

namespace
{
KeyEvent press(Key key, ModifierKeys modifiers = {})
{
    return KeyEvent{key, KeyAction::Down, modifiers};
}

// A window around one control, laid out, reporting to `events`.
struct EventsWindow
{
    HeadlessTextMeasurer measurer;
    Window               window;
    TestAutomationEvents events;

    explicit EventsWindow(std::unique_ptr<Element> content)
    {
        window.set_content(std::move(content));
        seams(window).set_automation_events(&events);
        relayout();
    }
    void relayout()
    {
        window.layout({500.0f, 400.0f}, measurer);
    }
    void key(Key k, ModifierKeys modifiers = {})
    {
        seams(window).handle_key(press(k, modifiers));
        seams(window).handle_key(KeyEvent{k, KeyAction::Up, modifiers});
        relayout();
    }
    [[nodiscard]] const std::string& last() const
    {
        static const std::string none = "(none)";
        return events.log.empty() ? none : events.log.back();
    }
};
} // namespace

TEST_CASE("Focus moving and a toggle flipping are reported, and nothing while no client listens", "[automation][events]")
{
    auto  stack = std::make_unique<StackControl>(Orientation::Vertical);
    auto* save  = stack->add(std::make_unique<ButtonControl>("Save"));
    stack->add(std::make_unique<CheckBoxControl>("Remember me"));
    EventsWindow w{std::move(stack)};
    (void)w.window.focus(*save);
    w.relayout();
    REQUIRE(w.events.log == std::vector<std::string>{"focus Button \"Save\""});

    w.key(Key::Tab);
    REQUIRE(w.last() == "focus CheckBox \"Remember me\"");
    w.key(Key::Space);
    REQUIRE(w.last() == "ToggleState \"Remember me\": Off -> On");

    const std::size_t before = w.events.log.size();
    w.events.listening_now   = false;
    w.key(Key::Tab);
    w.key(Key::Space);
    CHECK(w.events.log.size() == before);
}

TEST_CASE("The arrow keys in a tree report each row as focused", "[automation][events][tree_view]")
{
    auto tree = std::make_unique<TreeViewControl>();
    tree->set_roots({{.text = "Docs", .children = {{.text = "Plan"}}, .expanded = true}, {.text = "Notes"}});
    auto*        raw = tree.get();
    EventsWindow w{std::move(tree)};
    (void)w.window.focus(*raw);
    w.relayout();
    w.key(Key::ArrowDown);
    w.key(Key::ArrowDown);
    REQUIRE(w.last() == "focus TreeItem \"Plan\"");
    REQUIRE(automation_focus(w.window.focused())->automation_name() == "Plan");
    w.key(Key::ArrowDown);
    REQUIRE(w.last() == "focus TreeItem \"Notes\"");
}

TEST_CASE("A menu bar reports its header, then each item the keyboard reaches in the open menu",
          "[automation][events][menu]")
{
    auto bar = std::make_unique<MenuBarControl>();
    bar->set_items({MenuBarItem{.text = "File", .items = {{.text = "New"}, {.text = "Open"}}}});
    auto*        raw = bar.get();
    EventsWindow w{std::move(bar)};
    (void)w.window.focus(*raw);
    w.relayout();
    REQUIRE(w.last() == "focus MenuItem \"File\"");
    w.key(Key::ArrowDown); // opens with the first item focused
    REQUIRE(w.last() == "focus MenuItem \"New\"");
    w.key(Key::ArrowDown);
    REQUIRE(w.last() == "focus MenuItem \"Open\"");
    w.key(Key::Escape);
    REQUIRE(w.last() == "focus MenuItem \"File\"");
}

TEST_CASE("Tabs report the tab the arrow keys move to", "[automation][events][tabs]")
{
    auto tabs = std::make_unique<TabsControl>();
    tabs->add_tab("One", std::make_unique<TextControl>("1"));
    tabs->add_tab("Two", std::make_unique<TextControl>("2"));
    auto*        raw = tabs.get();
    EventsWindow w{std::move(tabs)};
    (void)w.window.focus(*raw);
    w.relayout();
    REQUIRE(w.last() == "focus TabItem \"One\"");
    w.key(Key::ArrowRight);
    REQUIRE(w.last() == "focus TabItem \"Two\"");
}

TEST_CASE("An open ComboBox lists its items and reports the highlighted one", "[automation][events][combo_box]")
{
    auto         combo = std::make_unique<ComboBoxControl>(std::vector<std::string>{"Red", "Green", "Blue"}, 0);
    auto*        raw   = combo.get();
    EventsWindow w{std::move(combo)};
    (void)w.window.focus(*raw);
    w.relayout();
    CHECK(automation_children(*raw).empty()); // closed: one node

    w.key(Key::ArrowDown, {.alt = true});
    REQUIRE(w.last() == "focus ListItem \"Red\"");
    const std::vector<Element*> top = automation_children(*raw);
    REQUIRE(top.size() == 1);
    REQUIRE(top[0]->automation_role() == AutomationRole::List);
    const std::vector<Element*> items = automation_children(*top[0]);
    REQUIRE(items.size() == 3);
    CHECK(automation_parent(*items[1]) == top[0]);
    CHECK(ui::automation_providers(*items[0]).selection_item->item_selected());

    w.key(Key::ArrowDown);
    REQUIRE(w.last() == "focus ListItem \"Green\"");

    // Selecting an item picks it and closes the list, as a click does.
    REQUIRE(ui::automation_providers(*items[2]).selection_item->select_item());
    w.relayout();
    CHECK(raw->selected_index() == 2);
    CHECK(automation_children(*raw).empty());
    REQUIRE(w.last() == "focus ComboBox \"\""); // back on the box, named by its header (none here)
    CHECK(std::get<std::string>(automation_value(*raw, AutomationProperty::Value)) == "Blue");
}

TEST_CASE("A table's row rebuilt by a layout is not reported again", "[automation][events][data-grid]")
{
    auto grid = std::make_unique<TableViewControl>();
    grid->set_columns({{.header = "Name", .width = 100.0f}});
    grid->set_rows({{"Ada"}, {"Grace"}});
    auto*        raw = grid.get();
    EventsWindow w{std::move(grid)};
    (void)w.window.focus(*raw);
    w.relayout();
    w.key(Key::ArrowDown);
    const std::size_t count = w.events.log.size();
    REQUIRE(w.last().starts_with("focus DataItem"));
    raw->set_column_width(0, 120.0f); // a layout that builds the rows again
    w.relayout();
    w.relayout();
    CHECK(w.events.log.size() == count);
}

TEST_CASE("RichText lists its hyperlink inlines as Hyperlinks that Invoke follows", "[automation][rich_text]")
{
    HeadlessTextMeasurer measurer;
    int                  clicks = 0;
    RichTextControl      text;
    text.set_blocks(
        {Paragraph{.inlines = {{.text = "Read the "}, {.text = "guide", .on_click = [&] { ++clicks; }}, {.text = "."}}}});
    (void)text.measure({400.0f, 200.0f}, measurer, Theme::default_light());
    text.arrange({10.0f, 10.0f, 400.0f, 200.0f});

    const std::vector<Element*> links = automation_children(text);
    REQUIRE(links.size() == 1);
    CHECK(links[0]->automation_role() == AutomationRole::Hyperlink);
    CHECK(links[0]->automation_name() == "guide");
    CHECK(automation_parent(*links[0]) == &text);
    CHECK(links[0]->bounds().width > 0.0f);
    REQUIRE(ui::automation_providers(*links[0]).invoke->invoke());
    CHECK(clicks == 1);
}

TEST_CASE("Menus opening and closing are reported, before the focus moves into them", "[automation][events][menu]")
{
    auto bar = std::make_unique<MenuBarControl>();
    bar->set_items({MenuBarItem{.text = "File", .items = {{.text = "New"}}}});
    auto*        raw = bar.get();
    EventsWindow w{std::move(bar)};
    (void)w.window.focus(*raw);
    w.relayout();
    const std::size_t start = w.events.log.size();
    w.key(Key::ArrowDown);
    REQUIRE(w.events.log.size() >= start + 2);
    CHECK(w.events.log[start].starts_with("menu opened"));
    CHECK(w.last() == "focus MenuItem \"New\"");
    CHECK_FALSE(w.events.structure.empty()); // the header's children changed: the menu came
    w.key(Key::Escape);
    w.window.tick(std::chrono::milliseconds(200)); // a menu counts as closed once its fade is done
    w.relayout();
    CHECK(std::ranges::count_if(w.events.log, [](const std::string& line) { return line.starts_with("menu closed"); }) == 1);
}

TEST_CASE("A row added next to the focused one is reported as a structure change", "[automation][events][tree_view]")
{
    auto tree = std::make_unique<TreeViewControl>();
    tree->set_roots({{.text = "A"}, {.text = "B"}});
    auto*        raw = tree.get();
    EventsWindow w{std::move(tree)};
    (void)w.window.focus(*raw);
    w.relayout();
    w.key(Key::ArrowDown);
    const std::size_t before = w.events.structure.size();
    w.relayout();
    CHECK(w.events.structure.size() == before); // nothing changed
    raw->set_roots({{.text = "A"}, {.text = "B"}, {.text = "C"}});
    w.relayout();
    REQUIRE(w.events.structure.size() == before + 1);
    CHECK(w.events.structure.back() == raw);
}

TEST_CASE("A table's cell stays the same node while its row is in view", "[automation][data-grid]")
{
    auto grid = std::make_unique<TableViewControl>();
    grid->set_columns({{.header = "Name", .width = 100.0f}, {.header = "Year", .width = 80.0f}});
    std::vector<std::vector<std::string>> rows;
    for (int i = 0; i < 40; ++i)
    {
        rows.push_back({"Row " + std::to_string(i), std::to_string(1900 + i)});
    }
    grid->set_rows(rows);
    auto*        raw = grid.get();
    EventsWindow w{std::move(grid)};

    const auto cell_at = [&](std::size_t row, std::size_t column)
    { return automation_providers(*raw).grid->grid_item(row, column); };
    ElementWatch first{cell_at(0, 1)};
    ElementWatch cell{cell_at(3, 1)};
    REQUIRE(first);
    REQUIRE(cell);
    const Rect before = cell.get()->bounds();

    raw->set_column_width(0, 130.0f);
    w.relayout();
    REQUIRE(cell);
    CHECK(cell.get() == cell_at(3, 1));
    CHECK(cell.get()->automation_name() == "1903");
    CHECK(cell.get()->bounds().x == before.x + 30.0f);
    CHECK(automation_parent(*cell.get())->automation_role() == AutomationRole::DataItem);

    const float row_height = before.height;
    seams(w.window).handle_pointer(
        {.position = before.center(), .action = PointerAction::Wheel, .wheel_delta = 2.0f * row_height});
    w.relayout();
    REQUIRE(cell);
    CHECK(cell.get() == cell_at(3, 1));
    CHECK(cell.get()->bounds().y == before.y - 2.0f * row_height);
    CHECK_FALSE(first); // scrolled out of view

    (void)raw->sort_by_column(1, TableViewSortDirection::Descending); // another row stands there now
    w.relayout();
    CHECK_FALSE(cell);

    ElementWatch top{cell_at(3, 1)};
    REQUIRE(top);
    raw->set_columns({{.header = "Year", .width = 100.0f}, {.header = "Name", .width = 80.0f}});
    w.relayout();
    CHECK_FALSE(top);
}

namespace
{
std::unique_ptr<NavigationShellControl> mail_shell(NavigationShellPaneDisplayMode mode)
{
    auto shell = std::make_unique<NavigationShellControl>();
    shell->set_pane_display_mode(mode);
    std::vector<NavEntry> items;
    items.emplace_back("Home");
    items.emplace_back("Folders").kind = NavEntryKind::Header;
    items.emplace_back().kind          = NavEntryKind::Separator;
    NavEntry mail{"Mail"};
    mail.expanded = true;
    mail.children.emplace_back("Inbox");
    mail.children.emplace_back("Sent");
    items.push_back(std::move(mail));
    shell->set_items(std::move(items));
    return shell;
}
Element* named(const Element& parent, std::string_view name)
{
    for (Element* child : automation_children(parent))
    {
        if (child->automation_name() == name)
        {
            return child;
        }
    }
    return nullptr;
}
} // namespace

TEST_CASE("A NavigationShell lists its entries, which select, invoke and expand", "[automation][navigation-shell]")
{
    auto         shell = mail_shell(NavigationShellPaneDisplayMode::Left);
    auto*        raw   = shell.get();
    EventsWindow w{std::move(shell)};

    std::string listed;
    for (const Element* child : automation_children(*raw))
    {
        if (child->automation_role() == AutomationRole::ListItem || child->automation_role() == AutomationRole::Text)
        {
            listed += child->automation_name() + ";";
        }
    }
    CHECK(listed == "Home;Folders;Mail;Inbox;Sent;Settings;");
    CHECK(named(*raw, "Folders")->automation_role() == AutomationRole::Text);
    CHECK(automation_providers(*named(*raw, "Folders")).invoke == nullptr);

    Element* sent = named(*raw, "Sent");
    CHECK(sent->bounds() == *raw->item_bounds(5));
    CHECK(automation_parent(*sent) == raw);
    REQUIRE(automation_providers(*sent).selection_item->select_item());
    CHECK(raw->selected_key() == "Sent");
    CHECK(automation_providers(*sent).selection_item->item_selected());
    REQUIRE(automation_providers(*named(*raw, "Settings")).invoke->invoke());
    CHECK(raw->selected_key() == "settings");

    Element* mail = named(*raw, "Mail");
    REQUIRE(automation_providers(*mail).expand_collapse != nullptr);
    CHECK(automation_providers(*mail).expand_collapse->expanded_state());
    REQUIRE(automation_providers(*mail).expand_collapse->set_expanded_state(false));
    w.relayout();
    CHECK(named(*raw, "Sent") == nullptr);

    const auto selected = [&]
    {
        std::vector<Element*> out;
        automation_providers(*raw).selection->selected_items(out);
        return out;
    };
    CHECK(selected() == std::vector<Element*>{named(*raw, "Settings")});

    raw->set_enabled(false);
    CHECK_FALSE(automation_providers(*named(*raw, "Home")).invoke->invoke());
    CHECK(raw->selected_key() == "settings");

    ElementWatch          home{named(*raw, "Home")};
    std::vector<NavEntry> others;
    others.emplace_back("Away");
    raw->set_items(std::move(others));
    CHECK_FALSE(home); // another entry has its place
}

TEST_CASE("An open pane's entries come after the content it covers", "[automation][navigation-shell]")
{
    auto         shell = mail_shell(NavigationShellPaneDisplayMode::LeftCompact);
    auto*        raw   = shell.get();
    auto*        page  = raw->set_content(std::make_unique<ButtonControl>("Page"));
    EventsWindow w{std::move(shell)};
    raw->set_pane_open(false);
    w.relayout();
    CHECK(automation_children(*raw).back() == page);

    raw->set_pane_open(true);
    w.relayout();
    CHECK(automation_children(*raw).front() == page);
    CHECK(named(*raw, "Mail") != nullptr);
}

TEST_CASE("A NavigationShell reports the entry the arrow keys reach", "[automation][events][navigation-shell]")
{
    auto         shell = mail_shell(NavigationShellPaneDisplayMode::Left);
    auto*        raw   = shell.get();
    EventsWindow w{std::move(shell)};
    (void)w.window.focus(*raw);
    w.relayout();
    CHECK(w.last() == "focus ListItem \"Home\"");
    w.key(Key::ArrowDown);
    CHECK(w.last() == "focus ListItem \"Mail\"");
}

TEST_CASE("A NavigationShell's flyout lists the group's entries", "[automation][events][navigation-shell]")
{
    auto         shell = mail_shell(NavigationShellPaneDisplayMode::LeftCompact);
    auto*        raw   = shell.get();
    EventsWindow w{std::move(shell)};
    raw->set_pane_open(false);
    w.relayout();
    (void)w.window.focus(*raw);
    CHECK(named(*raw, "Inbox") == nullptr);
    CHECK(named(*raw, "Folders") == nullptr); // headers take no room in the strip
    Element* mail = named(*raw, "Mail");
    REQUIRE(mail != nullptr);
    CHECK_FALSE(automation_providers(*mail).expand_collapse->expanded_state());

    w.key(Key::ArrowDown);
    w.key(Key::Enter);
    CHECK(automation_providers(*mail).expand_collapse->expanded_state());
    CHECK(w.last() == "focus ListItem \"Inbox\"");
    Element* inbox = automation_focus(w.window.focused());
    REQUIRE(inbox != nullptr);
    CHECK(inbox->bounds().width > 0.0f);
    REQUIRE(automation_providers(*inbox).invoke->invoke());
    CHECK(raw->selected_key() == "Inbox");
    CHECK_FALSE(raw->flyout_open());
}

TEST_CASE("The arrow keys report their entry in a flyout a client opened", "[automation][events][navigation-shell]")
{
    auto         shell = mail_shell(NavigationShellPaneDisplayMode::LeftCompact);
    auto*        raw   = shell.get();
    EventsWindow w{std::move(shell)};
    raw->set_pane_open(false);
    w.relayout();
    (void)w.window.focus(*raw);

    REQUIRE(automation_providers(*named(*raw, "Mail")).expand_collapse->set_expanded_state(true));
    w.relayout();
    CHECK(w.last() == "focus ListItem \"Inbox\"");
    w.key(Key::ArrowDown);
    CHECK(w.last() == "focus ListItem \"Sent\"");
}
