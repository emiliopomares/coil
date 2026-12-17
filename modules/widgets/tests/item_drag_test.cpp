// Dragging the items of lists and trees, and the layer that shows what is dragged.
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/drag_layer.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/item_view.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/tree_view.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::DragPayload;
using coil::core::IntentRouter;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;
using coil::widgets::DragLayer;
using coil::widgets::DropPlace;
using coil::widgets::ItemDragging;
using coil::widgets::ItemDrop;
using coil::widgets::ItemId;
using coil::widgets::ListView;
using coil::widgets::SelectionMode;
using coil::widgets::TreeItem;
using coil::widgets::TreeView;

using Ids = std::vector<ItemId>;

constexpr Color kMark = Color::fromHex(0x00FF00FFU);

/// A drop that happened: what, on which item and where.
struct Dropped {
    Ids what;
    std::optional<ItemId> item;
    DropPlace place;

    friend bool operator==(const Dropped&, const Dropped&) = default;
};

/// Runs presses and moves over a view 200 by 100 with rows of 20.
struct Harness {
    UiContext context;
    coil::render::testing::FakeTextEngine engine;
    coil::widgets::TextStyle text{.font = engine.addFont({}), .size = 10.0F};
    std::vector<Dropped> drops;
    std::unique_ptr<Widget> root;
    std::unique_ptr<IntentRouter> router;

    /// Drags the selection, as ids; takes what `accepts`, and logs it.
    ItemDragging dragging(std::function<const coil::widgets::ItemSelection&()> selection,
                          std::function<bool(const ItemDrop&)> accepts) {
        return {.start = [selection = std::move(selection)] -> std::optional<DragPayload> {
                    return DragPayload{"items", selection().ids()};
                },
                .accepts = std::move(accepts),
                .onDrop =
                    [this](const ItemDrop& drop) {
                        const Ids* const ids = drop.payload.get<Ids>();
                        drops.push_back({.what = ids != nullptr ? *ids : Ids{},
                                         .item = drop.item,
                                         .place = drop.place});
                    }};
    }

    void show(std::unique_ptr<Widget> made) {
        root = std::move(made);
        router = std::make_unique<IntentRouter>(context, root->handle());
        layOut();
    }

    void layOut() const {
        EXPECT_TRUE(
            coil::layout::layoutRoot(*root, {.width = 200.0F, .height = 100.0F}).has_value());
    }

    void press(float y, coil::platform::KeyModifiers modifiers = {}) const {
        static_cast<void>(router->route(coil::core::PointerDown{.window = {},
                                                                .pointer = {},
                                                                .position = {.x = 50.0F, .y = y},
                                                                .modifiers = modifiers}));
    }

    void move(float y) const {
        static_cast<void>(router->route(coil::core::PointerMove{
            .window = {}, .pointer = {}, .position = {.x = 50.0F, .y = y}}));
    }

    void release(float y) const {
        static_cast<void>(router->route(
            coil::core::PointerUp{.window = {}, .pointer = {}, .position = {.x = 50.0F, .y = y}}));
    }

    /// The rectangle of the mark that shows where a drop goes, if it is drawn.
    [[nodiscard]] std::optional<Rect> mark() const {
        coil::render::DrawList list;
        root->paintTree(list);
        for (const auto& command : list.commands()) {
            if (const auto* fill = std::get_if<coil::render::FillRect>(&command);
                fill != nullptr && fill->paint == coil::render::Paint{kMark}) {
                return fill->rect;
            }
            if (const auto* border = std::get_if<coil::render::StrokeBorder>(&command);
                border != nullptr && border->paint == coil::render::Paint{kMark}) {
                return border->rect;
            }
        }
        return std::nullopt;
    }
};

Rect row(float y, float height) {
    return Rect{.origin = {.x = 0.0F, .y = y}, .size = {.width = 200.0F, .height = height}};
}

/// Four rows, 0 to 3; row 2 takes nothing on it.
struct ListHarness : Harness {
    ListView* list = nullptr;

    ListHarness() {
        auto made = std::make_unique<ListView>(
            context,
            coil::widgets::ItemSource{.count = [] { return std::size_t{4}; },
                                      .id = {},
                                      .make = [](std::size_t) { return std::unique_ptr<Widget>{}; },
                                      .name = {}},
            20.0F, SelectionMode::Multiple, coil::widgets::ItemViewStyle{.dropMark = kMark});
        list = made.get();
        list->setDragging(dragging(
            [made = list] -> const coil::widgets::ItemSelection& { return made->selection(); },
            [](const ItemDrop& drop) {
                return drop.item != ItemId{.value = 2} || drop.place != DropPlace::On;
            }));
        show(std::move(made));
    }
};

TEST(ItemDragging, DropsGoBetweenItemsNearTheirEndsAndElseOnThem) {
    const ListHarness h;
    h.press(10);
    h.move(23);
    EXPECT_EQ(h.mark(), row(20, 2)) << "before row 1";
    h.move(30);
    EXPECT_EQ(h.mark(), row(20, 20)) << "on it";
    h.move(37);
    EXPECT_EQ(h.mark(), row(38, 2)) << "after it";
    h.move(52);
    EXPECT_EQ(h.mark(), row(58, 2)) << "row 2 takes nothing on it, so the near side";
    h.move(90);
    EXPECT_EQ(h.mark(), std::nullopt);
    h.release(90);
    EXPECT_EQ(h.drops,
              (std::vector<Dropped>{{.what = {{.value = 0}}, .item = {}, .place = DropPlace::On}}));
}

TEST(ItemDragging, APressOnOneOfSeveralSelectedItemsDragsThemAll) {
    const ListHarness h;
    h.list->select({{.value = 0}, {.value = 1}});
    h.press(30);
    EXPECT_EQ(h.list->selection().ids().size(), 2U) << "not yet";
    h.move(75);
    h.release(78);
    EXPECT_EQ(h.drops, (std::vector<Dropped>{{.what = {{.value = 0}, {.value = 1}},
                                              .item = ItemId{.value = 3},
                                              .place = DropPlace::After}}));
    EXPECT_EQ(h.list->selection().ids().size(), 2U);
    h.press(30);
    h.release(30);
    EXPECT_EQ(h.list->selection().ids(), (Ids{{.value = 1}})) << "a click leaves only that one";
}

TEST(ItemDragging, WhatIsGivenUpLeavesNoMark) {
    const ListHarness h;
    h.press(10);
    h.move(30);
    h.router->cancelDrag();
    EXPECT_EQ(h.mark(), std::nullopt);
    EXPECT_TRUE(h.drops.empty());
}

TEST(ItemDragging, AViewWithoutItDragsAndTakesNothing) {
    const ListHarness h;
    h.list->setDragging({});
    h.press(10);
    h.move(50);
    EXPECT_FALSE(h.router->drag().has_value());
}

/// Folder (1) with a file (2) in it, then a file (3). Only the folder takes things on it.
struct TreeHarness : Harness {
    TreeView* tree = nullptr;

    TreeHarness() {
        std::unique_ptr<TreeView> made =
            TreeView::create(context, engine, {.text = text, .dropMark = kMark, .rowHeight = 20.0F},
                             SelectionMode::Multiple);
        tree = made.get();
        const auto file = [](std::uint64_t id) {
            return TreeItem{.id = {.value = id}, .label = "file", .swatch = {}, .children = {}};
        };
        EXPECT_TRUE(
            tree->setItems(
                    {{.id = {.value = 1}, .label = "folder", .swatch = {}, .children = {file(2)}},
                     file(3)})
                .has_value());
        tree->setExpanded({.value = 1}, true);
        tree->setDragging(dragging(
            [made = tree] -> const coil::widgets::ItemSelection& { return made->selection(); },
            [](const ItemDrop& drop) {
                return drop.place != DropPlace::On || drop.item == ItemId{.value = 1};
            }));
        show(std::move(made));
    }
};

TEST(ItemDragging, ATreesMarkStartsAtTheItemsOwnLevel) {
    const TreeHarness h;
    h.press(50);
    h.move(10);
    EXPECT_EQ(h.mark(), row(0, 20));
    h.move(32);
    EXPECT_EQ(h.mark(), (Rect{.origin = {.x = 22.0F, .y = 38.0F},
                              .size = {.width = 178.0F, .height = 2.0F}}));
    h.release(32);
    EXPECT_EQ(h.drops, (std::vector<Dropped>{{.what = {{.value = 3}},
                                              .item = ItemId{.value = 2},
                                              .place = DropPlace::After}}));
}

TEST(ItemDragging, ATreeAlsoDragsAllSelectedItems) {
    const TreeHarness h;
    h.tree->selectItems({{.value = 2}, {.value = 3}});
    h.press(30);
    h.move(10);
    h.release(10);
    ASSERT_EQ(h.drops.size(), 1U);
    EXPECT_EQ(h.drops.front().what, (Ids{{.value = 2}, {.value = 3}}));
    h.press(30);
    h.release(30);
    EXPECT_EQ(h.tree->selection().ids(), (Ids{{.value = 2}}));
}

TEST(DragLayer, ShowsTheLabelBesideThePointerInsideTheWindow) {
    const ListHarness h;
    DragLayer layer{h.list->context(), h.engine, {.text = h.text, .acceptedBorder = kMark}};
    ASSERT_TRUE(coil::layout::layoutRoot(layer, {.width = 200.0F, .height = 100.0F}).has_value());
    layer.follow(*h.router);
    EXPECT_EQ(layer.boxBounds(), std::nullopt);
    h.press(10);
    h.move(30);
    layer.follow(*h.router);
    const Rect box = layer.boxBounds().value_or(Rect{});
    EXPECT_EQ(box.origin, (Point{.x = 60.0F, .y = 40.0F}));
    EXPECT_EQ(layer.automationSnapshot().info.name, "items");
    EXPECT_EQ(layer.findWidgetAt({.x = 65.0F, .y = 45.0F}), nullptr) << "input goes through";
    h.move(98);
    layer.follow(*h.router);
    EXPECT_EQ(layer.boxBounds().value_or(Rect{}).bottom(), 100.0F);
    h.release(98);
    layer.follow(*h.router);
    EXPECT_EQ(layer.boxBounds(), std::nullopt);
}

} // namespace
