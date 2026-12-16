// Menu shortcuts (ADR-0021), and the fakes for the menu bar and the file dialogs.
#include <coil/foundation/error.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/testing/fake_desktop.hpp>

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

namespace {

using coil::ErrorCode;
using coil::platform::commandFor;
using coil::platform::Key;
using coil::platform::KeyModifiers;
using coil::platform::KeyPressed;
using coil::platform::Menu;
using coil::platform::MenuCommand;
using coil::platform::Shortcut;
using coil::platform::ShortcutStyle;
using coil::platform::shortcutText;
using coil::platform::testing::FakeFileDialogs;
using coil::platform::testing::FakeMenuBar;

constexpr KeyModifiers kControl{.control = true};

std::vector<Menu> editMenus() {
    return {Menu{.title = "Edit",
                 .entries = {{.command = {.value = 1},
                              .label = "Undo",
                              .shortcut = Shortcut{.key = Key::Z, .modifiers = kControl}},
                             {.command = {.value = 2},
                              .label = "Redo",
                              .shortcut = Shortcut{.key = Key::Y, .modifiers = kControl},
                              .enabled = false}}}};
}

TEST(MenuShortcuts, FindTheEnabledEntryWithExactlyThoseKeys) {
    std::vector<Menu> menus = editMenus();
    const auto pressed = [&](Key key, KeyModifiers modifiers) {
        return commandFor(menus, KeyPressed{.window = {}, .key = key, .modifiers = modifiers});
    };
    EXPECT_EQ(pressed(Key::Z, kControl), MenuCommand{.value = 1});
    EXPECT_EQ(pressed(Key::Z, {}), std::nullopt);
    EXPECT_EQ(pressed(Key::Z, {.shift = true, .control = true}), std::nullopt);
    EXPECT_EQ(pressed(Key::Y, kControl), std::nullopt) << "disabled";
    menus.front().entries.back().enabled = true;
    EXPECT_EQ(pressed(Key::Y, kControl), MenuCommand{.value = 2});
}

TEST(MenuShortcuts, AreWrittenThePlatformsWay) {
    const Shortcut redo{.key = Key::Z, .modifiers = {.shift = true, .super = true}};
    EXPECT_EQ(shortcutText(redo, ShortcutStyle::Symbols), "⇧⌘Z");
    const Shortcut all{.key = Key::F12,
                       .modifiers = {.shift = true, .control = true, .alt = true, .super = true}};
    EXPECT_EQ(shortcutText(all, ShortcutStyle::Words), "Ctrl+Alt+Shift+Super+F12");
    const Shortcut erase{.key = Key::Backspace, .modifiers = {}};
    EXPECT_EQ(shortcutText(erase, ShortcutStyle::Symbols), "⌫");
    EXPECT_EQ(shortcutText(erase, ShortcutStyle::Words), "Backspace");
    EXPECT_EQ(shortcutText({.key = Key::Digit0, .modifiers = kControl}, ShortcutStyle::Words),
              "Ctrl+0");
    EXPECT_EQ(shortcutText({.key = Key::Super, .modifiers = {}}, ShortcutStyle::Words), "Super")
        << "the last key: the names line up with the keys";
}

TEST(FakeMenuBar, ChoosesOnlyWhatTheUserCould) {
    FakeMenuBar bar;
    bar.setMenus(editMenus());
    EXPECT_TRUE(bar.choose("Edit", "Undo").has_value());
    EXPECT_EQ(bar.choose("Edit", "Redo").error().code(), ErrorCode::Unavailable);
    EXPECT_EQ(bar.choose("File", "Undo").error().code(), ErrorCode::NotFound);
    EXPECT_EQ(bar.pollChosen(), std::vector<MenuCommand>{{.value = 1}});
    EXPECT_TRUE(bar.pollChosen().empty());
}

TEST(FakeFileDialogs, AnswersTheOldestDialogOnce) {
    FakeFileDialogs dialogs;
    EXPECT_FALSE(dialogs.answer(std::vector<std::string>{}).has_value()) << "none is open";
    const auto first = dialogs.show({.value = 1}, {});
    const auto second = dialogs.show({.value = 1}, {});
    ASSERT_TRUE(first.has_value() && second.has_value());
    EXPECT_NE(*first, *second);
    EXPECT_TRUE(dialogs.answer(std::vector<std::string>{"/a.png"}).has_value());
    EXPECT_EQ(dialogs.open().size(), 1U);
    const auto results = dialogs.pollResults();
    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results.front().dialog, *first);
    EXPECT_EQ(results.front().paths, std::vector<std::string>{"/a.png"});
    EXPECT_TRUE(dialogs.pollResults().empty());
}

} // namespace
