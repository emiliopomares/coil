// The real macOS menu bar (ADR-0021): what AppKit ends up holding, and what choosing items does.
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/platform_sdl3/sdl_window_system.hpp>

#include <SDL3/SDL_events.h>

#import <AppKit/AppKit.h>

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace {

using coil::platform::Key;
using coil::platform::Menu;
using coil::platform::MenuCommand;

std::vector<Menu> sampleMenus() {
    return {Menu{.title = "File",
                 .entries = {{.command = {.value = 10},
                              .label = "Save",
                              .shortcut = {{.key = Key::S, .modifiers = {.super = true}}}},
                             {.command = {.value = 11},
                              .label = "Save As…",
                              .shortcut = {{.key = Key::S,
                                            .modifiers = {.shift = true, .super = true}}},
                              .enabled = false},
                             {.command = {.value = 12},
                              .label = "Show Grid",
                              .checked = true,
                              .separatorAbove = true}}},
            Menu{.title = "Window",
                 .entries = {{.command = {.value = 20}, .label = "Previews"},
                             {.command = {.value = 21}, .label = "Minimap", .enabled = false}}}};
}

/// The window system with the real macOS driver and hidden windows, and its menu bar.
class CocoaMenuBarTest : public testing::Test {
protected:
    CocoaMenuBarTest() {
        auto made = coil::platform_sdl3::createSdlWindowSystem(
            {.videoDriver = "cocoa", .hiddenWindows = true});
        EXPECT_TRUE(made.has_value());
        if (made) {
            m_system = std::move(*made);
            auto menus = coil::platform_sdl3::menuBarOf(*m_system);
            EXPECT_TRUE(menus.has_value());
            m_bar = menus ? &menus->get() : nullptr;
        }
    }

    static std::vector<std::string> titles(NSMenu* menu) {
        std::vector<std::string> all;
        for (NSMenuItem* const item in menu.itemArray) {
            all.emplace_back(item.separatorItem ? "-" : item.title.UTF8String);
        }
        return all;
    }

    static NSMenu* menuNamed(NSString* title) {
        return [NSApp.mainMenu itemWithTitle:title].submenu;
    }

    static void choose(NSMenu* menu, NSString* title) {
        [menu performActionForItemAtIndex:[menu indexOfItemWithTitle:title]];
    }

    [[nodiscard]] coil::platform::WindowSystem* system() const { return m_system.get(); }
    [[nodiscard]] coil::platform::MenuBar* bar() const { return m_bar; }

private:
    std::unique_ptr<coil::platform::WindowSystem> m_system;
    coil::platform::MenuBar* m_bar = nullptr;
};

TEST_F(CocoaMenuBarTest, MenusSitBetweenTheApplicationAndWindowMenus) {
    ASSERT_NE(bar(), nullptr);
    const std::vector<std::string> before = titles(NSApp.windowsMenu);
    bar()->setMenus(sampleMenus());
    ASSERT_EQ(NSApp.mainMenu.numberOfItems, 3);
    EXPECT_STREQ([NSApp.mainMenu itemAtIndex:1].title.UTF8String, "File");
    EXPECT_EQ(titles(menuNamed(@"File")),
              (std::vector<std::string>{"Save", "Save As…", "-", "Show Grid"}));
    std::vector<std::string> window{"Previews", "Minimap", "-"};
    window.insert(window.end(), before.begin(), before.end());
    EXPECT_EQ(titles(NSApp.windowsMenu), window) << "ours first, then the system's own";

    std::vector<Menu> other = sampleMenus();
    other.pop_back();
    other.front().title = "Tools";
    bar()->setMenus(other);
    EXPECT_EQ(menuNamed(@"File"), nil);
    EXPECT_NE(menuNamed(@"Tools"), nil);
    EXPECT_EQ(titles(NSApp.windowsMenu), before);
    bar()->setMenus({});
    EXPECT_EQ(NSApp.mainMenu.numberOfItems, 2);
}

TEST_F(CocoaMenuBarTest, ItemsShowTheirShortcutCheckMarkAndState) {
    ASSERT_NE(bar(), nullptr);
    bar()->setMenus(sampleMenus());
    NSMenu* const file = menuNamed(@"File");
    [file update];
    EXPECT_STREQ([file itemAtIndex:0].keyEquivalent.UTF8String, "s");
    EXPECT_EQ([file itemAtIndex:0].keyEquivalentModifierMask, NSEventModifierFlagCommand);
    EXPECT_EQ([file itemAtIndex:1].keyEquivalentModifierMask,
              NSEventModifierFlagCommand | NSEventModifierFlagShift);
    EXPECT_TRUE([file itemAtIndex:0].enabled);
    EXPECT_FALSE([file itemAtIndex:1].enabled);
    EXPECT_EQ([file itemAtIndex:0].state, NSControlStateValueOff);
    EXPECT_EQ([file itemAtIndex:3].state, NSControlStateValueOn);
    [NSApp.windowsMenu update];
    EXPECT_TRUE([NSApp.windowsMenu itemWithTitle:@"Previews"].enabled);
    EXPECT_FALSE([NSApp.windowsMenu itemWithTitle:@"Minimap"].enabled);
}

TEST_F(CocoaMenuBarTest, ChoosingReportsTheCommandAndEndsTheWait) {
    ASSERT_NE(bar(), nullptr);
    bar()->setMenus(sampleMenus());
    static_cast<void>(system()->pollEvents());
    EXPECT_FALSE(SDL_HasEvent(SDL_EVENT_USER));
    choose(menuNamed(@"File"), @"Save");
    EXPECT_TRUE(SDL_HasEvent(SDL_EVENT_USER)) << "what ends the wait";
    choose(NSApp.windowsMenu, @"Previews");
    // Would outlast the test's time limit if choosing did not end it.
    EXPECT_TRUE(system()->waitEvents(std::chrono::hours{1}).empty());
    EXPECT_EQ(bar()->pollChosen(), (std::vector<MenuCommand>{{.value = 10}, {.value = 20}}));
    EXPECT_TRUE(bar()->pollChosen().empty());
}

TEST_F(CocoaMenuBarTest, AShortcutIsLeftToTheKeyPress) {
    ASSERT_NE(bar(), nullptr);
    bar()->setMenus(sampleMenus());
    NSEvent* const press = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                            location:NSZeroPoint
                                       modifierFlags:NSEventModifierFlagCommand
                                           timestamp:0
                                        windowNumber:0
                                             context:nil
                                          characters:@"s"
                         charactersIgnoringModifiers:@"s"
                                           isARepeat:NO
                                             keyCode:1];
    ASSERT_NE(press, nil);
    [NSApp postEvent:press atStart:YES];
    static_cast<void>(system()->pollEvents());
    EXPECT_TRUE(bar()->pollChosen().empty());
}

TEST(CocoaMenuBar, LeavesWithTheWindowSystem) {
    {
        auto system = coil::platform_sdl3::createSdlWindowSystem(
            {.videoDriver = "cocoa", .hiddenWindows = true});
        ASSERT_TRUE(system.has_value());
        coil::platform_sdl3::menuBarOf(**system)->get().setMenus(sampleMenus());
    }
    EXPECT_EQ([NSApp.mainMenu itemWithTitle:@"File"], nil);
}

} // namespace
