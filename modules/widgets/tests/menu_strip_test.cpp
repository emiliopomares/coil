// MenuStrip: opening, changing and leaving menus, what is chosen, and who has the keyboard.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/menu_strip.hpp>
#include <coil/widgets/theme.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using coil::core::NavigationDirection;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::platform::Menu;
using coil::platform::MenuCommand;
using coil::widgets::ContextMenu;
using coil::widgets::MenuStrip;

constexpr coil::platform::WindowId kWindow{.value = 1};
constexpr coil::platform::PointerId kMouse{.value = 1};

using Commands = std::vector<MenuCommand>;

/// The strip on top, 30 high, and the other children over everything.
class Root final : public coil::core::Widget {
public:
    explicit Root(coil::core::UiContext& ui)
        : Widget(ui) {}

protected:
    void arrangeContent(Rect area) override {
        for (std::size_t index = 0; index < childCount(); ++index) {
            Rect place = area;
            place.size.height = index == 0 ? 30.0F : area.size.height;
            childAt(index).arrange(place);
        }
    }
};

[[nodiscard]] std::vector<Menu> someMenus() {
    return {
        {.title = "File",
         .entries = {{.command = {.value = 1}, .label = "Open", .shortcut = {}},
                     {.command = {.value = 2}, .label = "Save", .shortcut = {}}}},
        {.title = "Empty", .entries = {}},
        {.title = "View",
         .entries = {{.command = {.value = 3},
                      .label = "Grid",
                      .shortcut = {},
                      .checked = true,
                      .separatorAbove = false},
                     {.command = {.value = 4}, .label = "Off", .shortcut = {}, .enabled = false}}}};
}

struct Harness {
    Harness() {
        strip = &root.addChild(std::make_unique<MenuStrip>(
            context, engine, coil::widgets::Theme{.font = engine.addFont({})}.menuStripStyle()));
        popup = &root.addChild(strip->takePopup());
        strip->setMenus(someMenus());
        root.setFocusable(true);
        EXPECT_TRUE(coil::layout::layoutRoot(root, Size{.width = 800.0F, .height = 600.0F}));
        EXPECT_TRUE(router.setFocus(root.handle()).has_value());
    }

    [[nodiscard]] Point title(std::size_t index) const {
        const Rect place = strip->titleBounds(index);
        return {.x = place.left() + 3.0F, .y = place.top() + 3.0F};
    }

    [[nodiscard]] Point entry(std::size_t index) const {
        const Rect place = popup->itemBounds(index).value_or(Rect{});
        return {.x = place.left() + 3.0F, .y = place.top() + 3.0F};
    }

    void move(Point at) {
        static_cast<void>(router.route(
            coil::core::PointerMove{.window = kWindow, .pointer = kMouse, .position = at}));
    }

    void press(Point at) {
        static_cast<void>(
            router.route(coil::core::PointerDown{.window = kWindow,
                                                 .pointer = kMouse,
                                                 .button = coil::platform::PointerButton::Primary,
                                                 .position = at}));
    }

    void release(Point at) {
        static_cast<void>(
            router.route(coil::core::PointerUp{.window = kWindow,
                                               .pointer = kMouse,
                                               .button = coil::platform::PointerButton::Primary,
                                               .position = at}));
    }

    void click(Point at) {
        press(at);
        release(at);
        EXPECT_TRUE(strip->follow(router).has_value());
    }

    void navigate(NavigationDirection direction) {
        static_cast<void>(
            router.route(coil::core::Navigate{.window = kWindow, .direction = direction}));
    }

    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    Root root{context};
    MenuStrip* strip = nullptr;
    ContextMenu* popup = nullptr;
    coil::core::IntentRouter router{context, root.handle()};
};

TEST(MenuStrip, AClickOpensAMenuBelowItsTitleAndAnotherChoosesFromIt) {
    Harness h;
    h.click(h.title(0));
    EXPECT_EQ(h.strip->openTitle(), 0U);
    const Rect menu = h.popup->menuBounds().value_or(Rect{});
    EXPECT_FLOAT_EQ(menu.left(), h.strip->titleBounds(0).left());
    EXPECT_FLOAT_EQ(menu.top(), 30.0F);
    h.click(h.entry(1));
    EXPECT_EQ(h.strip->openTitle(), std::nullopt);
    EXPECT_EQ(h.strip->pollChosen(), (Commands{{.value = 2}}));
    EXPECT_EQ(h.strip->pollChosen(), Commands{}) << "each once";
}

TEST(MenuStrip, OnePressCanGoFromTheTitleToTheEntry) {
    Harness h;
    h.press(h.title(0));
    h.move(h.entry(0));
    h.release(h.entry(0));
    EXPECT_EQ(h.strip->pollChosen(), (Commands{{.value = 1}}));
}

TEST(MenuStrip, WhileOneIsOpenThePointerOpensTheOthers) {
    Harness h;
    h.move(h.title(2));
    EXPECT_EQ(h.strip->openTitle(), std::nullopt);
    h.click(h.title(0));
    h.move(h.title(2));
    EXPECT_EQ(h.strip->openTitle(), 2U);
    EXPECT_EQ(h.popup->item(0).label, "Grid");
    EXPECT_EQ(h.popup->item(0).checked, true);
    EXPECT_EQ(h.popup->item(1).checked, false) << "room for the tick";
    EXPECT_FALSE(h.popup->item(1).enabled);
}

TEST(MenuStrip, AClickOnTheOpenTitleOrElsewhereClosesIt) {
    Harness h;
    h.click(h.title(0));
    h.click(h.title(0));
    EXPECT_EQ(h.strip->openTitle(), std::nullopt);
    h.click(h.title(0));
    h.click({.x = 700.0F, .y = 10.0F});
    EXPECT_EQ(h.strip->openTitle(), std::nullopt) << "beside the titles";
    h.click(h.title(0));
    h.click({.x = 700.0F, .y = 500.0F});
    EXPECT_EQ(h.strip->openTitle(), std::nullopt);
    h.click(h.title(1));
    EXPECT_EQ(h.strip->openTitle(), std::nullopt) << "nothing is in it";
    EXPECT_EQ(h.strip->pollChosen(), Commands{});
}

TEST(MenuStrip, TheKeyboardGoesToTheMenuAndBackAndLeftAndRightChangeMenus) {
    Harness h;
    h.strip->openMenu(0);
    EXPECT_TRUE(h.strip->follow(h.router).has_value());
    EXPECT_EQ(h.router.focused(), h.popup->handle());
    h.navigate(NavigationDirection::Right);
    EXPECT_EQ(h.strip->openTitle(), 2U) << "past the empty one";
    h.navigate(NavigationDirection::Right);
    EXPECT_EQ(h.strip->openTitle(), 0U);
    h.navigate(NavigationDirection::Left);
    EXPECT_EQ(h.strip->openTitle(), 2U);
    h.navigate(NavigationDirection::Down);
    static_cast<void>(h.router.route(coil::core::Activate{.window = kWindow}));
    EXPECT_TRUE(h.strip->follow(h.router).has_value());
    EXPECT_EQ(h.router.focused(), h.root.handle());
    EXPECT_EQ(h.strip->pollChosen(), (Commands{{.value = 3}}));
}

TEST(MenuStrip, NewMenusShowWhenOpenedAgainAndFewerCloseTheOpenOne) {
    Harness h;
    h.click(h.title(0));
    std::vector<Menu> menus = someMenus();
    menus.front().entries.front().label = "Reopen";
    h.strip->setMenus(menus);
    EXPECT_EQ(h.popup->item(0).label, "Open");
    h.click(h.title(0));
    h.click(h.title(0));
    EXPECT_EQ(h.popup->item(0).label, "Reopen");
    h.strip->setMenus({});
    EXPECT_EQ(h.strip->openTitle(), std::nullopt);
}

TEST(MenuStrip, ShowsItsTitlesToAutomationAsParts) {
    Harness h;
    h.click(h.title(2));
    const coil::core::AutomationNode strip = h.strip->automationSnapshot();
    ASSERT_EQ(strip.children.size(), 3U);
    const coil::core::AutomationNode& view = strip.children.back();
    EXPECT_TRUE(view.part);
    EXPECT_EQ(view.info.role, coil::core::AutomationRole::MenuItem);
    EXPECT_EQ(view.info.name, "View");
    EXPECT_TRUE(view.info.state.expanded);
    EXPECT_FALSE(strip.children.front().info.state.expanded);
    EXPECT_EQ(view.bounds, h.strip->titleBounds(2));
    const coil::core::AutomationNode menu = h.popup->automationSnapshot();
    ASSERT_EQ(menu.children.size(), 2U);
    EXPECT_EQ(menu.children.front().info.name, "Grid");
    EXPECT_FALSE(menu.children.back().info.state.enabled);
}

} // namespace
