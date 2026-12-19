// ActionSet and Toolbar: one action, offered by menus, tool buttons and shortcuts.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/widgets/actions.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/toolbar.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace {

using coil::core::IntentRouter;
using coil::core::UiContext;
using coil::foundation::Point;
using coil::platform::Key;
using coil::platform::KeyModifiers;
using coil::platform::KeyPressed;
using coil::platform::MenuCommand;
using coil::platform::Shortcut;
using coil::render::DrawSurface;
using coil::widgets::Action;
using coil::widgets::ActionSet;
using coil::widgets::Toolbar;
using coil::widgets::ToolButton;

constexpr MenuCommand kSave{.value = 1};
constexpr MenuCommand kUndo{.value = 2};
constexpr MenuCommand kGrid{.value = 3};
constexpr MenuCommand kUnknown{.value = 9};
constexpr Shortcut kUndoKey{.key = Key::Z, .modifiers = {.control = true}};

/// Save, always there; Undo, which can be disabled; and Grid, a switch.
struct Harness {
    ActionSet actions;
    std::vector<std::string> ran;
    bool canUndo = true;
    bool grid = false;

    Harness() {
        actions.add(Action{.id = kSave,
                           .label = "Save",
                           .shortcut = {},
                           .run = [this] { ran.emplace_back("save"); },
                           .isEnabled = {},
                           .isChecked = {}});
        actions.add(Action{.id = kUndo,
                           .label = "Undo",
                           .shortcut = kUndoKey,
                           .run = [this] { ran.emplace_back("undo"); },
                           .isEnabled = [this] { return canUndo; },
                           .isChecked = {}});
        actions.add(Action{.id = kGrid,
                           .label = "Grid",
                           .shortcut = {},
                           .run = [this] { grid = !grid; },
                           .isEnabled = {},
                           .isChecked = [this] { return grid; }});
    }
};

KeyPressed press(Key key, KeyModifiers modifiers) {
    return {.window = {}, .key = key, .modifiers = modifiers, .repeat = false};
}

TEST(ActionSet, RunsEnabledActionsByIdAndByShortcut) {
    Harness h;
    EXPECT_TRUE(h.actions.run(kSave));
    EXPECT_FALSE(h.actions.run(kUnknown));
    EXPECT_TRUE(h.actions.run(press(Key::Z, {.control = true})));
    EXPECT_FALSE(h.actions.run(press(Key::Z, {.shift = true, .control = true})));
    EXPECT_FALSE(h.actions.run(press(Key::A, {})));
    h.canUndo = false;
    EXPECT_FALSE(h.actions.run(kUndo));
    EXPECT_FALSE(h.actions.run(press(Key::Z, {.control = true})));
    EXPECT_EQ(h.ran, (std::vector<std::string>{"save", "undo"}));
}

TEST(ActionSet, MakesMenusInGroupsWithTheStateOfTheMoment) {
    Harness h;
    h.canUndo = false;
    h.grid = true;
    const std::vector<coil::platform::Menu> menus =
        h.actions.menus({{.title = "File", .groups = {{kSave}}},
                         {.title = "Edit", .groups = {{kUndo, kUnknown}, {kGrid}}}});
    const std::vector<coil::platform::Menu> expected{
        {.title = "File", .entries = {{.command = kSave, .label = "Save", .shortcut = {}}}},
        {.title = "Edit",
         .entries = {{.command = kUndo, .label = "Undo", .shortcut = kUndoKey, .enabled = false},
                     {.command = kGrid,
                      .label = "Grid",
                      .shortcut = {},
                      .checked = true,
                      .separatorAbove = true}}}};
    EXPECT_EQ(menus, expected);
}

TEST(ActionSet, ListsItsIdsAndNamesCommandsAfterLabels) {
    EXPECT_EQ(coil::widgets::commandIdOf("Save As..."), "save-as");
    EXPECT_EQ(coil::widgets::commandIdOf("Undo"), "undo");
    EXPECT_EQ(coil::widgets::commandIdOf("  Add  Node 2 "), "add-node-2");
    EXPECT_EQ(coil::widgets::commandIdOf("..."), "");
    coil::widgets::ActionSet actions;
    actions.add({.id = {.value = 7}, .label = "A", .run = [] {}});
    actions.add({.id = {.value = 3}, .label = "B", .run = [] {}});
    EXPECT_EQ(actions.ids(),
              (std::vector<coil::platform::MenuCommand>{{.value = 7}, {.value = 3}}));
}

TEST(ActionSet, AlternateShortcutsRunAnActionAndAreNotShown) {
    ActionSet actions;
    int runs = 0;
    actions.add({.id = kSave,
                 .label = "Save",
                 .shortcut = kUndoKey,
                 .alternates = {{.key = Key::F, .modifiers = {}}},
                 .run = [&runs] { ++runs; },
                 .isEnabled = {},
                 .isChecked = {}});
    EXPECT_TRUE(
        actions.run(KeyPressed{.window = {}, .key = Key::F, .modifiers = {}, .repeat = false}));
    EXPECT_EQ(runs, 1);
    EXPECT_FALSE(actions.run(
        KeyPressed{.window = {}, .key = Key::F, .modifiers = {.shift = true}, .repeat = false}));
    EXPECT_EQ(actions.hint(kSave), "Save (" + coil::platform::shortcutText(kUndoKey) + ")");
}

TEST(ActionSet, MakesItemsForAContextMenu) {
    const Harness h;
    const std::vector<coil::widgets::MenuItem> items = h.actions.items({{kUndo}, {kGrid}});
    ASSERT_EQ(items.size(), 2U);
    EXPECT_EQ(items.front().checked, std::nullopt);
    EXPECT_EQ(items.front().shortcut, coil::platform::shortcutText(kUndoKey));
    EXPECT_EQ(items.back().checked, std::optional{false});
    EXPECT_TRUE(items.back().separatorAbove);
    items.back().onChoose();
    EXPECT_TRUE(h.grid);
    EXPECT_EQ(h.actions.hint(kSave), "Save");
    EXPECT_EQ(h.actions.hint(kUndo), "Undo (" + coil::platform::shortcutText(kUndoKey) + ")");
    EXPECT_EQ(h.actions.hint(kUnknown), "");
}

/// A tool bar with Undo, a line and Grid, whose buttons are 30 wide, 2 apart and 4 from the edges.
struct BarHarness : Harness {
    UiContext context;
    Toolbar bar{context, actions};
    IntentRouter router{context, bar.handle()};

    BarHarness() {
        bar.addAction(kUndo, {.surface = {.value = 7}, .size = {.width = 18, .height = 18}});
        bar.addSeparator();
        bar.addAction(kGrid);
        layOut();
    }

    void layOut() {
        EXPECT_TRUE(coil::layout::layoutRoot(bar, {.width = 300.0F, .height = 38.0F}).has_value());
    }

    void click(const ToolButton& button) {
        const Point at{.x = button.bounds().left() + 5.0F, .y = button.bounds().top() + 5.0F};
        static_cast<void>(router.route(
            coil::core::PointerDown{.window = {}, .pointer = {}, .position = at, .modifiers = {}}));
        static_cast<void>(
            router.route(coil::core::PointerUp{.window = {}, .pointer = {}, .position = at}));
        bar.refresh();
        layOut();
    }

    /// How opaque the only picture is drawn.
    [[nodiscard]] float opacity() const {
        coil::render::DrawList list;
        bar.paintTree(list);
        for (const auto& command : list.commands()) {
            if (const auto* drawn = std::get_if<DrawSurface>(&command)) {
                return drawn->view.tint.a;
            }
        }
        return -1.0F;
    }
};

TEST(Toolbar, ItsButtonsRunTheirActionsAndShowTheirState) {
    BarHarness h;
    const ToolButton* const undo = h.bar.button(kUndo);
    const ToolButton* const grid = h.bar.button(kGrid);
    ASSERT_TRUE(undo != nullptr && grid != nullptr);
    EXPECT_EQ(undo->bounds().left(), 4.0F);
    EXPECT_GT(grid->bounds().left(), undo->bounds().right() + 2.0F);
    h.click(*grid);
    EXPECT_TRUE(h.grid);
    EXPECT_TRUE(grid->isChecked());
    EXPECT_TRUE(grid->automationSnapshot().info.state.checked);
    h.click(*undo);
    EXPECT_EQ(h.ran, std::vector<std::string>{"undo"});
    EXPECT_EQ(h.opacity(), 1.0F);
    h.canUndo = false;
    h.click(*undo); // It was enabled when it was pressed, but the action is not.
    EXPECT_EQ(h.ran.size(), 1U);
    EXPECT_FALSE(undo->isEnabled());
    EXPECT_LT(h.opacity(), 1.0F);
    EXPECT_EQ(h.bar.button(kSave), nullptr);
}

TEST(Toolbar, ItsBackgroundCoversItsPadding) {
    UiContext context;
    const ActionSet actions;
    const coil::render::Color fill = coil::render::Color::fromHex(0x112233FFU);
    Toolbar bar{context, actions, {.panel = {.background = fill, .border = {}}}};
    ASSERT_TRUE(coil::layout::layoutRoot(bar, {.width = 300.0F, .height = 38.0F}).has_value());
    coil::render::DrawList list;
    bar.paintTree(list);
    EXPECT_TRUE(std::ranges::any_of(list.commands(), [&bar](const auto& command) {
        const auto* const rect = std::get_if<coil::render::FillRoundedRect>(&command);
        return rect != nullptr && rect->rect == bar.bounds();
    }));
}

TEST(Toolbar, AClickLeavesTheFocusWhereItWas) {
    BarHarness h;
    h.click(*h.bar.button(kUndo));
    EXPECT_EQ(h.router.focused(), coil::core::WidgetHandle{});
    EXPECT_EQ(h.bar.button(kUndo)->tooltip({}), h.actions.hint(kUndo));
}

} // namespace
