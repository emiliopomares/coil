// ItemSelection, ItemGrid, ListView and TileView: many items, of which only those in view exist.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/item_view.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::EditAction;
using coil::core::IntentRouter;
using coil::core::NavigationDirection;
using coil::core::Reply;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::platform::KeyModifiers;
using coil::platform::PointerButton;
using coil::widgets::ItemGrid;
using coil::widgets::ItemId;
using coil::widgets::ItemSelection;
using coil::widgets::ItemSource;
using coil::widgets::ItemView;
using coil::widgets::ItemViewStyle;
using coil::widgets::ListView;
using coil::widgets::SelectionMode;
using coil::widgets::TileView;

using Ids = std::vector<std::uint64_t>;

constexpr float kRow = 20.0F;
constexpr Size kView{.width = 200.0F, .height = 100.0F};
constexpr KeyModifiers kShift{.shift = true};

std::vector<ItemId> itemIds(const Ids& values) {
    std::vector<ItemId> ids;
    ids.reserve(values.size());
    for (const std::uint64_t value : values) {
        ids.push_back({.value = value});
    }
    return ids;
}

Ids valuesOf(const std::vector<ItemId>& ids) {
    Ids values;
    values.reserve(ids.size());
    for (const ItemId id : ids) {
        values.push_back(id.value);
    }
    return values;
}

TEST(ItemSelection, AModeLimitsHowManyItemsAreSelected) {
    ItemSelection none{SelectionMode::None};
    EXPECT_FALSE(none.assign(itemIds({1, 2})));
    EXPECT_TRUE(none.ids().empty());
    ItemSelection single{SelectionMode::Single};
    EXPECT_TRUE(single.assign(itemIds({3, 1})));
    EXPECT_EQ(valuesOf(single.ids()), (Ids{3}));
    EXPECT_TRUE(single.toggle({.value = 4}));
    EXPECT_EQ(valuesOf(single.ids()), (Ids{4}));
    ItemSelection multiple{SelectionMode::Multiple};
    EXPECT_TRUE(multiple.assign(itemIds({3, 1, 3})));
    EXPECT_EQ(valuesOf(multiple.ids()), (Ids{1, 3}));
    EXPECT_FALSE(multiple.assign(itemIds({1, 3}))) << "the same items";
}

TEST(ItemSelection, ARangeKeepsItsAnchor) {
    ItemSelection selection{SelectionMode::Multiple};
    EXPECT_TRUE(selection.toggle({.value = 5}));
    EXPECT_TRUE(selection.extend(itemIds({5, 6, 7}), {.value = 7}));
    EXPECT_EQ(selection.anchor(), ItemId{.value = 5});
    EXPECT_EQ(selection.current(), ItemId{.value = 7});
    EXPECT_TRUE(selection.prune([](ItemId id) { return id.value != 5; }));
    EXPECT_EQ(valuesOf(selection.ids()), (Ids{6, 7}));
    EXPECT_EQ(selection.anchor(), std::nullopt);
    EXPECT_TRUE(selection.clear());
    EXPECT_EQ(selection.current(), std::nullopt);
}

TEST(ItemGrid, PlacesItemsInRowsAndFindsThemAgain) {
    const ItemGrid grid{
        .count = 7, .columns = 3, .cell = {.width = 30.0F, .height = 10.0F}, .gap = 5.0F};
    EXPECT_EQ(grid.rows(), 3U);
    EXPECT_EQ(grid.height(), 40.0);
    EXPECT_EQ(grid.top(6), 30.0);
    EXPECT_EQ(grid.left(5), 70.0F);
    EXPECT_EQ(grid.at(71.0F, 16.0), std::optional<std::size_t>{5});
    EXPECT_EQ(grid.at(71.0F, 12.0), std::nullopt) << "in the gap";
    EXPECT_EQ(grid.at(36.0F, 31.0), std::nullopt) << "after the last";
    EXPECT_EQ(grid.at(106.0F, 1.0), std::nullopt) << "beside the last column";
    EXPECT_EQ(grid.visible(10.0, 10.0), (std::pair<std::size_t, std::size_t>{0, 6}));
    EXPECT_EQ(grid.visible(30.0, 100.0), (std::pair<std::size_t, std::size_t>{6, 7}));
}

/// An item's widget: it counts how many of them exist, and may take presses.
class Cell final : public Widget {
public:
    Cell(UiContext& context, std::size_t& alive, bool takesPresses)
        : Widget(context)
        , m_alive{&alive}
        , m_takesPresses{takesPresses} {
        ++*m_alive;
    }

    ~Cell() override { --*m_alive; }

    Cell(const Cell&) = delete;
    Cell& operator=(const Cell&) = delete;
    Cell(Cell&&) = delete;
    Cell& operator=(Cell&&) = delete;

    [[nodiscard]] Reply onIntent(const coil::core::RoutedIntent& event) override {
        const bool takes =
            m_takesPresses && std::holds_alternative<coil::core::PointerDown>(event.intent());
        return takes ? Reply::handled() : Reply::unhandled();
    }

private:
    std::size_t* m_alive;
    bool m_takesPresses;
};

/// Drives a view over `ids`, the app's data.
struct Harness {
    Ids ids;
    std::size_t alive = 0;
    bool cellsTakePresses = false;
    UiContext context;
    std::unique_ptr<ItemView> view;
    std::unique_ptr<IntentRouter> router;
    int selections = 0;
    std::vector<std::size_t> activated;

    explicit Harness(std::size_t count)
        : ids(count) {
        std::ranges::iota(ids, 100U);
    }

    ItemSource source() {
        return {.count = [this] { return ids.size(); },
                .id = [this](std::size_t index) { return ItemId{.value = ids.at(index)}; },
                .make =
                    [this](std::size_t) {
                        return std::make_unique<Cell>(context, alive, cellsTakePresses);
                    },
                .name = [this](std::size_t index) { return std::to_string(ids.at(index)); }};
    }

    void show(std::unique_ptr<ItemView> made) {
        view = std::move(made);
        view->setOnSelect([this] { ++selections; });
        view->setOnActivate([this](std::size_t index) { activated.push_back(index); });
        router = std::make_unique<IntentRouter>(context, view->handle());
        layOut();
    }

    void layOut() const { EXPECT_TRUE(coil::layout::layoutRoot(*view, kView).has_value()); }

    void route(const coil::core::Intent& intent) const {
        static_cast<void>(router->route(intent));
        layOut();
    }

    void press(Point at, KeyModifiers modifiers = {}, std::uint32_t clicks = 1,
               PointerButton button = PointerButton::Primary) const {
        route(coil::core::PointerDown{.window = {},
                                      .pointer = {},
                                      .button = button,
                                      .position = at,
                                      .modifiers = modifiers,
                                      .clicks = clicks});
        route(coil::core::PointerUp{.window = {}, .pointer = {}, .button = button, .position = at});
    }

    void pressRow(std::size_t row, KeyModifiers modifiers = {}) const {
        press({.x = 50.0F, .y = (static_cast<float>(row) * kRow) + 5.0F}, modifiers);
    }

    void navigate(NavigationDirection direction) const {
        route(coil::core::Navigate{.window = {}, .direction = direction});
    }

    void edit(EditAction action) const { route(coil::core::Edit{.window = {}, .action = action}); }

    [[nodiscard]] Ids selected() const { return valuesOf(view->selection().ids()); }
};

/// A list in which several items can be selected.
struct ListHarness : Harness {
    explicit ListHarness(std::size_t count, SelectionMode mode = SelectionMode::Multiple,
                         ItemViewStyle style = {})
        : Harness(count) {
        show(std::make_unique<ListView>(context, source(), kRow, mode, style));
    }
};

TEST(ListView, OnlyTheItemsInViewHaveAWidget) {
    ListHarness h{1'000'000};
    EXPECT_EQ(h.alive, 5U);
    h.view->scrollTo(500'000);
    h.layOut();
    EXPECT_LE(h.alive, 6U);
    EXPECT_NE(h.view->widgetOf(500'000), nullptr);
    EXPECT_EQ(h.view->widgetOf(0), nullptr);
    EXPECT_EQ(h.view->itemBounds(500'000).top(), kView.height - kRow);
    EXPECT_EQ(h.view->itemBounds(499'999).top(), kView.height - (2.0F * kRow))
        << "exact, however far down";
}

TEST(ListView, ScrollingKeepsTheWidgetsThatStayInView) {
    ListHarness h{100};
    const Widget* const third = h.view->widgetOf(3);
    ASSERT_NE(third, nullptr);
    h.route(coil::core::Scroll{.window = {}, .position = {.x = 5, .y = 5}, .deltaY = -1.0F});
    EXPECT_EQ(h.view->scrollOffset(), 48.0);
    EXPECT_EQ(h.view->widgetOf(3), third);
    EXPECT_EQ(h.view->widgetOf(1), nullptr);
    EXPECT_EQ(h.view->itemAt({.x = 5.0F, .y = 0.0F}), std::optional<std::size_t>{2});
}

TEST(ListView, PressesSelectTogglesAndExtend) {
    const ListHarness h{20};
    const KeyModifiers command = coil::platform::commandModifier();
    h.pressRow(1);
    EXPECT_EQ(h.selected(), (Ids{101}));
    h.pressRow(3, kShift);
    EXPECT_EQ(h.selected(), (Ids{101, 102, 103}));
    h.pressRow(0, kShift);
    EXPECT_EQ(h.selected(), (Ids{100, 101})) << "from the same anchor";
    h.pressRow(4, command);
    EXPECT_EQ(h.selected(), (Ids{100, 101, 104}));
    h.pressRow(0, command);
    EXPECT_EQ(h.selected(), (Ids{101, 104}));
    EXPECT_EQ(h.selections, 5);
    h.pressRow(2);
    h.pressRow(2);
    EXPECT_EQ(h.selections, 6) << "nothing changed the second time";
}

TEST(ListView, InSingleModeModifiersDoNothingSpecial) {
    const ListHarness h{20, SelectionMode::Single};
    h.pressRow(1);
    h.pressRow(3, kShift);
    EXPECT_EQ(h.selected(), (Ids{103}));
    h.edit(EditAction::SelectAll);
    EXPECT_EQ(h.selected(), (Ids{103}));
}

TEST(ListView, APressBelowTheItemsClearsTheSelection) {
    const ListHarness h{2};
    h.pressRow(1);
    h.pressRow(4, kShift);
    EXPECT_EQ(h.selected(), (Ids{101}));
    h.pressRow(4);
    EXPECT_TRUE(h.selected().empty());
}

TEST(ListView, TheKeyboardMovesExtendsAndActivates) {
    ListHarness h{50};
    h.pressRow(0);
    h.navigate(NavigationDirection::Down);
    EXPECT_EQ(h.selected(), (Ids{101}));
    h.edit(EditAction::SelectDown);
    h.edit(EditAction::SelectDown);
    EXPECT_EQ(h.selected(), (Ids{101, 102, 103}));
    h.edit(EditAction::SelectUp);
    EXPECT_EQ(h.selected(), (Ids{101, 102}));
    h.edit(EditAction::MovePageDown);
    EXPECT_EQ(h.selected(), (Ids{107}));
    EXPECT_NE(h.view->widgetOf(7), nullptr) << "scrolled into view";
    h.edit(EditAction::MoveLineEnd);
    EXPECT_EQ(h.selected(), (Ids{149}));
    EXPECT_EQ(h.view->scrollOffset(), 900.0);
    h.navigate(NavigationDirection::Down);
    EXPECT_EQ(h.selected(), (Ids{149}));
    h.route(coil::core::Activate{});
    EXPECT_EQ(h.activated, (std::vector<std::size_t>{49}));
    h.edit(EditAction::SelectLineStart);
    EXPECT_EQ(h.selected().size(), 50U);
    h.edit(EditAction::MoveLineStart);
    EXPECT_EQ(h.selected(), (Ids{100}));
    h.edit(EditAction::SelectAll);
    EXPECT_EQ(h.selected().size(), 50U);
}

TEST(ListView, ADoubleClickActivates) {
    const ListHarness h{5};
    h.press({.x = 5, .y = 45});
    EXPECT_TRUE(h.activated.empty());
    h.press({.x = 5, .y = 45}, {}, 2);
    EXPECT_EQ(h.activated, (std::vector<std::size_t>{2}));
}

TEST(ListView, WhatAnItemsWidgetTakesDoesNotSelect) {
    Harness h{5};
    h.cellsTakePresses = true;
    h.show(std::make_unique<ListView>(h.context, h.source(), kRow));
    h.pressRow(1);
    EXPECT_TRUE(h.selected().empty());
}

TEST(ListView, ASecondaryPressSelectsAndTheMenuIsAskedFor) {
    ListHarness h{10};
    std::vector<Point> asked;
    h.view->setOnContextMenu([&asked](Point at) { asked.push_back(at); });
    h.pressRow(0);
    h.pressRow(1, kShift);
    h.press({.x = 5, .y = 25}, {}, 1, PointerButton::Secondary);
    EXPECT_EQ(h.selected(), (Ids{100, 101})) << "on the selection, which stays";
    h.press({.x = 5, .y = 65}, {}, 1, PointerButton::Secondary);
    EXPECT_EQ(h.selected(), (Ids{103}));
    h.route(coil::core::OpenContextMenu{.window = {}, .position = {.x = 5, .y = 65}});
    EXPECT_EQ(asked, (std::vector<Point>{{.x = 5, .y = 65}}));
}

TEST(ListView, TheSelectionFollowsTheItemsWhenTheDataChanges) {
    ListHarness h{10};
    h.pressRow(1);
    h.pressRow(3, kShift);
    const int before = h.selections;
    std::ranges::reverse(h.ids); // 109 ... 100
    std::erase(h.ids, 102U);
    h.view->refresh();
    h.layOut();
    EXPECT_EQ(h.selected(), (Ids{101, 103}));
    EXPECT_EQ(h.selections, before);
    h.navigate(NavigationDirection::Down);
    EXPECT_EQ(h.selected(), (Ids{101})) << "down from 103, in the new order";
    h.ids.clear();
    h.view->refresh();
    h.layOut();
    EXPECT_EQ(h.alive, 0U);
    EXPECT_TRUE(h.selected().empty());
    h.navigate(NavigationDirection::Down);
    EXPECT_TRUE(h.selected().empty());
}

TEST(ListView, SelectTakesOnlyItemsThatExist) {
    ListHarness h{10};
    h.view->select(itemIds({105, 300, 101}));
    EXPECT_EQ(h.selected(), (Ids{101, 105}));
    EXPECT_EQ(h.selections, 0);
}

/// The colours of the fills drawn by `view`, top to bottom.
std::vector<coil::render::Color> fills(const Widget& view) {
    coil::render::DrawList list;
    view.paintTree(list);
    std::vector<coil::render::Color> colors;
    for (const auto& command : list.commands()) {
        const auto* const fill = std::get_if<coil::render::FillRoundedRect>(&command);
        if (fill != nullptr && fill->rect.size.width > 100.0F) {
            colors.push_back(std::get_if<coil::render::Color>(&fill->paint) != nullptr
                                 ? std::get<coil::render::Color>(fill->paint)
                                 : coil::render::Color{});
        }
    }
    return colors;
}

TEST(ListView, ShowsStripesHoverAndSelection) {
    using coil::render::Color;
    const ItemViewStyle style{.stripe = Color::fromHex(0x111111FFU),
                              .hovered = Color::fromHex(0x222222FFU),
                              .selected = Color::fromHex(0x333333FFU),
                              .focusedSelected = Color::fromHex(0x444444FFU)};
    ListHarness h{3, SelectionMode::Single, style};
    EXPECT_EQ(fills(*h.view), (std::vector{style.stripe}));
    h.pressRow(0);
    h.route(coil::core::PointerMove{.window = {}, .pointer = {}, .position = {.x = 5, .y = 45}});
    EXPECT_EQ(fills(*h.view), (std::vector{style.focusedSelected, style.stripe, style.hovered}));
    h.router->clearFocus();
    EXPECT_EQ(fills(*h.view).front(), style.selected);
}

TEST(ListView, AutomationNamesTheItemsInView) {
    ListHarness h{100};
    h.pressRow(1);
    const coil::core::AutomationNode node = h.view->automationSnapshot();
    EXPECT_EQ(node.info.role, coil::core::AutomationRole::List);
    const auto& items = node.children.front().children;
    ASSERT_EQ(items.size(), 5U);
    EXPECT_EQ(items.at(1).info.name, "101");
    EXPECT_EQ(items.at(1).info.role, coil::core::AutomationRole::ListItem);
    EXPECT_TRUE(items.at(1).info.state.selected);
    EXPECT_FALSE(items.at(0).info.state.selected);
}

TEST(TileView, FillsRowsAndTheKeyboardMovesBothWays) {
    Harness h{50};
    // 200 wide, less the scroll bar: four tiles of 40 with gaps of 5.
    h.show(std::make_unique<TileView>(h.context, h.source(), Size{.width = 40.0F, .height = 40.0F},
                                      5.0F));
    EXPECT_EQ(h.view->itemBounds(5).origin, (Point{.x = 45.0F, .y = 45.0F}));
    EXPECT_EQ(h.alive, 12U);
    h.press({.x = 50, .y = 50});
    EXPECT_EQ(h.selected(), (Ids{105}));
    h.navigate(NavigationDirection::Down);
    EXPECT_EQ(h.selected(), (Ids{109}));
    h.navigate(NavigationDirection::Left);
    EXPECT_EQ(h.selected(), (Ids{108}));
    h.navigate(NavigationDirection::Up);
    h.navigate(NavigationDirection::Right);
    EXPECT_EQ(h.selected(), (Ids{105}));
    h.press({.x = 42, .y = 50});
    EXPECT_TRUE(h.selected().empty()) << "between two tiles";
}

} // namespace
