// ContextMenu: a popup list of actions opened at a point; chooses by click or keyboard and closes
// on a press outside it.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/label.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::Activate;
using coil::core::AutomationNode;
using coil::core::AutomationRole;
using coil::core::Cancel;
using coil::core::IntentRouter;
using coil::core::Navigate;
using coil::core::NavigationDirection;
using coil::core::OpenContextMenu;
using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::Scroll;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::layoutRoot;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::Paint;
using coil::render::testing::FakeTextEngine;
using coil::widgets::ContextMenu;
using coil::widgets::ContextMenuStyle;
using coil::widgets::MenuItem;
using coil::widgets::TextStyle;

constexpr WindowId kWindow{.value = 1};
constexpr PointerId kMouse{.value = 1};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

Point centre(Rect r) {
    return Point{.x = r.left() + (r.size.width / 2.0F), .y = r.top() + (r.size.height / 2.0F)};
}

/// A widget that draws nothing: the stacking root.
class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

/// Covers the window under the menu: counts the presses it gets and opens the menu where an
/// OpenContextMenu lands, with `open`.
class Target final : public Widget {
public:
    explicit Target(UiContext& ui)
        : Widget(ui) {}

    Reply onIntent(const RoutedIntent& event) override {
        if (std::holds_alternative<PointerDown>(event.intent())) {
            ++presses;
            return Reply::handled();
        }
        if (const auto* request = std::get_if<OpenContextMenu>(&event.intent())) {
            requests.push_back(request->position);
            if (open) {
                open(request->position);
            }
            return Reply::handled();
        }
        return Reply::unhandled();
    }

    int presses = 0;
    std::vector<Point> requests;
    std::function<void(Point)> open;
};

/// A 400 x 300 root holding a Target and the menu on top. Font size 10: glyphs 5 x 10, so rows
/// are 10 + 5 + 5 = 20 high; "Disconnect wires" is 80 wide, so the menu is its minimum, 140.
struct Harness {
    Harness() {
        const auto font = engine.addFont({});
        style = ContextMenuStyle{
            .text =
                TextStyle{.font = font, .size = 10.0F, .color = Color::fromRgba8(255, 255, 255)}};
        target = &root.addChild(std::make_unique<Target>(context));
        menu = &root.addChild(ContextMenu::create(context, engine, style));
        EXPECT_TRUE(layoutRoot(root, Size{.width = 400.0F, .height = 300.0F}));
    }

    /// Duplicate, Disconnect wires (disabled if `disabled`), then Delete under a separator.
    std::vector<MenuItem> items(bool disabled = false) {
        return std::vector<MenuItem>{
            MenuItem{.label = "Duplicate",
                     .onChoose = [this] { chosen.emplace_back("Duplicate"); }},
            MenuItem{.label = "Disconnect wires",
                     .onChoose = [this] { chosen.emplace_back("Disconnect wires"); },
                     .enabled = !disabled},
            MenuItem{.label = "Delete",
                     .onChoose =
                         [this] {
                             chosen.emplace_back("Delete");
                             openWhenChosen = menu->isOpen();
                         },
                     .separatorAbove = true}};
    }

    void openAt(Point at, bool disabled = false) { EXPECT_TRUE(menu->open(at, items(disabled))); }

    void move(Point at) {
        static_cast<void>(
            router.route(PointerMove{.window = kWindow, .pointer = kMouse, .position = at}));
    }

    void press(Point at, PointerButton button = PointerButton::Primary) {
        static_cast<void>(router.route(
            PointerDown{.window = kWindow, .pointer = kMouse, .button = button, .position = at}));
    }

    void release(Point at, PointerButton button = PointerButton::Primary) {
        static_cast<void>(router.route(
            PointerUp{.window = kWindow, .pointer = kMouse, .button = button, .position = at}));
    }

    void click(Point at) {
        press(at);
        release(at);
    }

    [[nodiscard]] Rect row(std::size_t index) const {
        const std::optional<Rect> bounds = menu->itemBounds(index);
        EXPECT_TRUE(bounds.has_value());
        return bounds.value_or(Rect{});
    }

    UiContext context;
    FakeTextEngine engine;
    ContextMenuStyle style;
    Box root{context};
    IntentRouter router{context, root.handle()};
    Target* target = nullptr;
    ContextMenu* menu = nullptr;
    std::vector<std::string> chosen;
    bool openWhenChosen = true;
};

TEST(ContextMenu, ClosedItDrawsNothingAndLetsEveryPointThrough) {
    Harness h;
    EXPECT_FALSE(h.menu->isOpen());
    EXPECT_EQ(h.menu->menuBounds(), std::nullopt);
    h.press({.x = 50, .y = 50});
    EXPECT_EQ(h.target->presses, 1);
    DrawList list;
    h.menu->paintTree(list);
    for (const auto& command : list.commands()) {
        EXPECT_FALSE(std::holds_alternative<FillRect>(command));
        EXPECT_FALSE(std::holds_alternative<DrawGlyphRun>(command));
    }
}

TEST(ContextMenu, OpensAtThePointWithRowsAndASeparatorGap) {
    Harness h;
    h.openAt({.x = 50, .y = 40});
    ASSERT_TRUE(h.menu->isOpen());
    EXPECT_EQ(h.menu->highlighted(), std::nullopt);
    // 4 + 20 + 20 + 9 (separator) + 20 + 4.
    EXPECT_EQ(h.menu->menuBounds(), std::optional<Rect>{rect(50, 40, 140, 77)});
    EXPECT_EQ(h.row(0), rect(50, 44, 140, 20));
    EXPECT_EQ(h.row(1), rect(50, 64, 140, 20));
    EXPECT_EQ(h.row(2), rect(50, 93, 140, 20));
    EXPECT_TRUE(h.menu->isFocusable());
}

TEST(ContextMenu, NearTheBottomRightCornerItMovesLeftAndUpToStayInside) {
    Harness h;
    h.openAt({.x = 380, .y = 290});
    EXPECT_EQ(h.menu->menuBounds(), std::optional<Rect>{rect(260, 223, 140, 77)});
}

TEST(ContextMenu, AWideLabelWidensTheMenu) {
    const Harness h;
    std::vector<MenuItem> wide{MenuItem{.label = std::string(30, 'x')}};
    ASSERT_TRUE(h.menu->open({.x = 0, .y = 0}, std::move(wide)));
    // 12 + 150 + 24.
    EXPECT_EQ(h.menu->menuBounds(), std::optional<Rect>{rect(0, 0, 186, 28)});
}

TEST(ContextMenu, ThePointerHighlightsAnItemAndAReleaseOnItClosesThenChoosesIt) {
    Harness h;
    h.openAt({.x = 50, .y = 40});
    h.move(centre(h.row(2)));
    EXPECT_EQ(h.menu->highlighted(), std::optional<std::size_t>{2});
    h.move({.x = 10, .y = 10});
    EXPECT_EQ(h.menu->highlighted(), std::nullopt);
    h.click(centre(h.row(2)));
    EXPECT_FALSE(h.menu->isOpen());
    EXPECT_FALSE(h.menu->isFocusable());
    EXPECT_EQ(h.chosen, std::vector<std::string>{"Delete"});
    EXPECT_FALSE(h.openWhenChosen);
    EXPECT_EQ(h.target->presses, 0);
}

TEST(ContextMenu, ADisabledItemIsDimmedAndCannotBeHighlightedOrChosen) {
    Harness h;
    h.openAt({.x = 50, .y = 40}, true);
    h.move(centre(h.row(1)));
    EXPECT_EQ(h.menu->highlighted(), std::nullopt);
    h.click(centre(h.row(1)));
    EXPECT_TRUE(h.menu->isOpen());
    EXPECT_TRUE(h.chosen.empty());

    DrawList list;
    h.menu->paintTree(list);
    std::vector<Color> colours;
    for (const auto& command : list.commands()) {
        if (const auto* run = std::get_if<DrawGlyphRun>(&command)) {
            colours.push_back(run->color);
        }
    }
    EXPECT_EQ(colours,
              (std::vector<Color>{h.style.text.color, h.style.disabledText, h.style.text.color}));
}

TEST(ContextMenu, APressOutsideClosesItAndGoesNoFurtherNorDoesItsRelease) {
    Harness h;
    h.openAt({.x = 50, .y = 40});
    h.press({.x = 300, .y = 250});
    EXPECT_FALSE(h.menu->isOpen());
    // The release still goes to the menu, which captured the press, and stops there.
    EXPECT_TRUE(h.router
                    .route(PointerUp{.window = kWindow,
                                     .pointer = kMouse,
                                     .button = PointerButton::Primary,
                                     .position = {.x = 300, .y = 250}})
                    .isHandled());
    EXPECT_TRUE(h.chosen.empty());
    EXPECT_EQ(h.target->presses, 0);
    h.press({.x = 300, .y = 250});
    EXPECT_EQ(h.target->presses, 1);
}

TEST(ContextMenu, ARightClickElsewhereClosesItAndTheRequestThatFollowsReopensItThere) {
    Harness h;
    h.target->open = [&h](Point at) { h.openAt(at); };
    static_cast<void>(
        h.router.route(OpenContextMenu{.window = kWindow, .position = {.x = 50, .y = 40}}));
    ASSERT_TRUE(h.menu->isOpen());
    EXPECT_EQ(h.target->requests, (std::vector<Point>{Point{.x = 50, .y = 40}}));

    // The mapper's order for a right-click: press, release, then the request.
    h.press({.x = 200, .y = 150}, PointerButton::Secondary);
    h.release({.x = 200, .y = 150}, PointerButton::Secondary);
    EXPECT_FALSE(h.menu->isOpen());
    static_cast<void>(
        h.router.route(OpenContextMenu{.window = kWindow, .position = {.x = 200, .y = 150}}));
    ASSERT_TRUE(h.menu->isOpen());
    EXPECT_EQ(h.menu->menuBounds(), std::optional<Rect>{rect(200, 150, 140, 77)});
    EXPECT_EQ(h.target->presses, 0);
}

TEST(ContextMenu, WhileOpenItSwallowsScrollingAndRequestsInsideIt) {
    Harness h;
    h.target->open = [&h](Point at) { h.openAt(at); };
    h.openAt({.x = 50, .y = 40});
    const Point inside = centre(h.row(0));
    EXPECT_TRUE(
        h.router.route(Scroll{.window = kWindow, .position = inside, .deltaY = 1.0F}).isHandled());
    static_cast<void>(h.router.route(OpenContextMenu{.window = kWindow, .position = inside}));
    EXPECT_TRUE(h.target->requests.empty());
}

TEST(ContextMenu, TheKeyboardMovesOverEnabledItemsChoosesAndCancels) {
    Harness h;
    h.openAt({.x = 50, .y = 40}, true);
    ASSERT_TRUE(h.router.setFocus(h.menu->handle()));
    const auto key = [&h](const coil::core::Intent& intent) {
        return h.router.route(intent).isHandled();
    };
    EXPECT_TRUE(key(Navigate{.window = kWindow, .direction = NavigationDirection::Down}));
    EXPECT_EQ(h.menu->highlighted(), std::optional<std::size_t>{0});
    EXPECT_TRUE(key(Navigate{.window = kWindow, .direction = NavigationDirection::Down}));
    EXPECT_EQ(h.menu->highlighted(), std::optional<std::size_t>{2}); // skips the disabled one
    EXPECT_TRUE(key(Navigate{.window = kWindow, .direction = NavigationDirection::Down}));
    EXPECT_EQ(h.menu->highlighted(), std::optional<std::size_t>{0}); // wraps
    EXPECT_TRUE(key(Navigate{.window = kWindow, .direction = NavigationDirection::Up}));
    EXPECT_EQ(h.menu->highlighted(), std::optional<std::size_t>{2});
    EXPECT_TRUE(key(Navigate{.window = kWindow, .direction = NavigationDirection::Next}));
    EXPECT_TRUE(key(Activate{.window = kWindow}));
    EXPECT_EQ(h.chosen, std::vector<std::string>{"Delete"});
    EXPECT_FALSE(h.menu->isOpen());

    h.openAt({.x = 50, .y = 40});
    ASSERT_TRUE(h.router.setFocus(h.menu->handle()));
    EXPECT_TRUE(key(Navigate{.window = kWindow, .direction = NavigationDirection::Up}));
    EXPECT_EQ(h.menu->highlighted(), std::optional<std::size_t>{2}); // from the bottom
    EXPECT_TRUE(key(Cancel{.window = kWindow}));
    EXPECT_FALSE(h.menu->isOpen());
    EXPECT_EQ(h.chosen.size(), 1U);
}

TEST(ContextMenu, DrawsTheHighlightedRowAndTheSeparator) {
    Harness h;
    h.openAt({.x = 50, .y = 40});
    h.move(centre(h.row(1)));
    DrawList list;
    h.menu->paintTree(list);
    std::vector<FillRect> fills;
    for (const auto& command : list.commands()) {
        if (const auto* fill = std::get_if<FillRect>(&command)) {
            fills.push_back(*fill);
        }
    }
    // The separator: in the middle of the 9-DIP gap above Delete, inset 12 on both sides.
    EXPECT_EQ(fills, (std::vector<FillRect>{
                         {.rect = h.row(1), .paint = Paint{h.style.highlightedRow}},
                         {.rect = rect(62, 88, 116, 1), .paint = Paint{h.style.separator}}}));
}

void navigate(Harness& h, NavigationDirection direction) {
    static_cast<void>(h.router.route(Navigate{.window = kWindow, .direction = direction}));
}

/// Align (Left, Right > (Far, Near)), then Snap, which is checked and has a shortcut.
std::vector<MenuItem> nested(std::vector<std::string>& chosen) {
    const auto leaf = [&chosen](const char* label) {
        return MenuItem{.label = label, .onChoose = [&chosen, text = std::string{label}] {
                            chosen.push_back(text);
                        }};
    };
    MenuItem right{.label = "Right", .onChoose = [&chosen] { chosen.emplace_back("Right"); }};
    right.submenu = {leaf("Far"), leaf("Near")};
    MenuItem alignment{.label = "Align", .onChoose = {}};
    alignment.submenu = {leaf("Left"), std::move(right)};
    MenuItem snap = leaf("Snap");
    snap.checked = true;
    snap.shortcut = "Ctrl+G";
    return {std::move(alignment), std::move(snap)};
}

/// The rectangle of the menu at `level`; empty if it is not open.
Rect menuRect(const ContextMenu& menu, std::size_t level) {
    return menu.menuBounds(level).value_or(Rect{});
}

/// The middle of an item that must be on show.
Point middleOf(const ContextMenu& menu, std::size_t index, std::size_t level) {
    return centre(menu.itemBounds(index, level).value_or(Rect{}));
}

TEST(ContextMenu, SubmenusOpenUnderThePointerAndTheirItemsCanBeChosen) {
    Harness h;
    ASSERT_TRUE(h.menu->open({.x = 10.0F, .y = 10.0F}, nested(h.chosen)).has_value());
    h.move(middleOf(*h.menu, 0, 0));
    ASSERT_EQ(h.menu->openLevels(), 2U);
    // Beside its item, with the first rows level.
    EXPECT_EQ(menuRect(*h.menu, 1).left(), menuRect(*h.menu, 0).right());
    EXPECT_EQ(middleOf(*h.menu, 0, 1).y, middleOf(*h.menu, 0, 0).y);
    h.click(middleOf(*h.menu, 0, 0));
    EXPECT_TRUE(h.menu->isOpen()) << "an item with a submenu is not chosen itself";
    h.move(middleOf(*h.menu, 1, 1));
    ASSERT_EQ(h.menu->openLevels(), 3U);
    h.click(middleOf(*h.menu, 1, 2));
    EXPECT_EQ(h.chosen, (std::vector<std::string>{"Near"}));
    EXPECT_FALSE(h.menu->isOpen());
}

TEST(ContextMenu, MovingToAnotherItemClosesTheSubmenuComingBackToItsItemDoesNot) {
    Harness h;
    ASSERT_TRUE(h.menu->open({.x = 10.0F, .y = 10.0F}, nested(h.chosen)).has_value());
    h.move(middleOf(*h.menu, 0, 0));
    h.move(middleOf(*h.menu, 0, 1));
    h.move(middleOf(*h.menu, 0, 0));
    EXPECT_EQ(h.menu->openLevels(), 2U);
    EXPECT_EQ(h.menu->highlighted(1), std::nullopt);
    h.move(middleOf(*h.menu, 1, 0));
    EXPECT_EQ(h.menu->openLevels(), 1U);
}

TEST(ContextMenu, ASubmenuWithoutRoomOnTheRightOpensOnTheLeft) {
    Harness h;
    ASSERT_TRUE(h.menu->open({.x = 399.0F, .y = 10.0F}, nested(h.chosen)).has_value());
    h.move(middleOf(*h.menu, 0, 0));
    EXPECT_EQ(menuRect(*h.menu, 1).right(), menuRect(*h.menu, 0).left());
}

TEST(ContextMenu, TheKeyboardGoesInAndOutOfSubmenus) {
    Harness h;
    ASSERT_TRUE(h.menu->open({.x = 10.0F, .y = 10.0F}, nested(h.chosen)).has_value());
    ASSERT_TRUE(h.router.setFocus(h.menu->handle()).has_value());
    navigate(h, NavigationDirection::Down);
    EXPECT_EQ(h.menu->openLevels(), 1U) << "the arrow keys pass over submenus";
    navigate(h, NavigationDirection::Right);
    EXPECT_EQ(h.menu->highlighted(1), 0U);
    navigate(h, NavigationDirection::Left);
    EXPECT_EQ(h.menu->openLevels(), 1U);
    EXPECT_EQ(h.menu->highlighted(0), 0U);
    static_cast<void>(h.router.route(Activate{.window = kWindow}));
    EXPECT_EQ(h.menu->openLevels(), 2U);
    static_cast<void>(h.router.route(Cancel{.window = kWindow}));
    EXPECT_EQ(h.menu->openLevels(), 1U);
    static_cast<void>(h.router.route(Cancel{.window = kWindow}));
    EXPECT_FALSE(h.menu->isOpen());
    EXPECT_TRUE(h.chosen.empty());
}

TEST(ContextMenu, TicksAndShortcutsMakeRoomForThemselves) {
    Harness h;
    ASSERT_TRUE(h.menu->open({}, nested(h.chosen)).has_value());
    // 12 + 18 for the tick, "Align" 25, 24 + "Ctrl+G" 30, 18 for the arrow, 24.
    EXPECT_EQ(menuRect(*h.menu, 0).size.width, 151.0F);
}

TEST(ContextMenu, ReopeningReplacesTheItemsAndClearsTheHighlight) {
    Harness h;
    h.openAt({.x = 50, .y = 40});
    h.move(centre(h.row(0)));
    std::vector<MenuItem> other{MenuItem{.label = "Select all"}};
    ASSERT_TRUE(h.menu->open({.x = 10, .y = 10}, std::move(other)));
    EXPECT_EQ(h.menu->itemCount(), 1U);
    EXPECT_EQ(h.menu->item(0).label, "Select all");
    EXPECT_EQ(h.menu->highlighted(), std::nullopt);
}

TEST(ContextMenu, ExposesTheHighlightedItemToAutomation) {
    Harness h;
    EXPECT_EQ(h.menu->automationSnapshot().info.role, AutomationRole::Menu);
    EXPECT_FALSE(h.menu->automationSnapshot().info.state.enabled);
    h.openAt({.x = 50, .y = 40});
    h.move(centre(h.row(0)));
    EXPECT_TRUE(h.menu->automationSnapshot().info.state.enabled);
    EXPECT_EQ(h.menu->automationSnapshot().info.name, "Duplicate");
}

TEST(ContextMenu, ShowsItsOpenItemsToAutomationAsParts) {
    Harness h;
    EXPECT_TRUE(h.menu->automationSnapshot().children.empty()) << "closed, it shows no items";
    ASSERT_TRUE(h.menu->open({.x = 10.0F, .y = 10.0F}, nested(h.chosen)).has_value());
    h.move(middleOf(*h.menu, 0, 0));
    const AutomationNode menu = h.menu->automationSnapshot();
    ASSERT_EQ(menu.children.size(), 2U);
    const AutomationNode& align = menu.children.front();
    const AutomationNode& snap = menu.children.back();
    EXPECT_TRUE(align.part);
    EXPECT_EQ(align.id.value(), "menu#0/item#0");
    EXPECT_EQ(align.info.role, AutomationRole::MenuItem);
    EXPECT_EQ(align.info.name, "Align");
    EXPECT_TRUE(align.info.state.selected);
    EXPECT_TRUE(align.info.state.expanded);
    EXPECT_EQ(align.bounds, h.menu->itemBounds(0).value_or(Rect{}));
    EXPECT_EQ(align.widget, h.menu->handle());
    // The open submenu's items sit inside the item they belong to.
    ASSERT_EQ(align.children.size(), 2U);
    EXPECT_EQ(align.children.back().id.value(), "menu#0/item#0/item#1");
    EXPECT_EQ(align.children.back().info.name, "Right");
    EXPECT_EQ(align.children.back().bounds, h.menu->itemBounds(1, 1).value_or(Rect{}));
    EXPECT_EQ(snap.info.name, "Snap");
    EXPECT_EQ(snap.info.description, "Ctrl+G");
    EXPECT_TRUE(snap.info.state.checked);
    EXPECT_FALSE(snap.info.state.expanded);
    EXPECT_EQ(snap.info.actions, std::vector<std::string>{"press"});
}

TEST(ContextMenu, DisabledItemsOfferNothingToAutomation) {
    Harness h;
    h.openAt({.x = 50, .y = 40}, true);
    const AutomationNode menu = h.menu->automationSnapshot();
    ASSERT_EQ(menu.children.size(), 3U);
    const AutomationNode& wires = menu.children.at(1);
    EXPECT_EQ(wires.info.name, "Disconnect wires");
    EXPECT_FALSE(wires.info.state.enabled);
    EXPECT_TRUE(wires.info.actions.empty());
}

} // namespace
