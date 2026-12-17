// TableView: rows of cells in columns that the user resizes and sorts by.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/table_view.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using coil::core::IntentRouter;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::platform::CursorShape;
using coil::render::testing::FakeTextEngine;
using coil::widgets::ItemId;
using coil::widgets::Label;
using coil::widgets::TableSort;
using coil::widgets::TableView;

/// 100 rows of a name, an empty cell and a size, in a view 400 wide and 124 high: the header and
/// five rows.
struct Harness {
    UiContext context;
    FakeTextEngine engine;
    coil::widgets::TextStyle text{.font = engine.addFont({}), .size = 13.0F};
    std::unique_ptr<TableView> table = make();
    IntentRouter router{context, table->handle()};
    std::vector<TableSort> sorts;

    Harness() {
        table->setOnSort([this](TableSort sort) { sorts.push_back(sort); });
        layOut();
    }

    std::unique_ptr<TableView> make() {
        auto made = TableView::create(
            context, engine,
            {{.title = "Name", .width = 100.0F},
             {.title = "Kind", .width = 60.0F, .sortable = false},
             {.title = "Size", .width = 80.0F}},
            {.count = [] { return std::size_t{100}; },
             .id = {},
             .make = [this](std::size_t row, std::size_t column) -> std::unique_ptr<Widget> {
                 if (column == 1) {
                     return nullptr;
                 }
                 auto label =
                     Label::create(context, engine, text, std::to_string((row * 10) + column));
                 return label ? std::move(*label) : nullptr;
             },
             .name = {}},
            coil::widgets::SelectionMode::Single,
            {.title = text, .headerHeight = 24.0F, .rowHeight = 20.0F, .cellPadding = 8.0F});
        EXPECT_TRUE(made.has_value());
        return std::move(made).value_or(nullptr);
    }

    void layOut() const {
        EXPECT_TRUE(
            coil::layout::layoutRoot(*table, {.width = 400.0F, .height = 124.0F}).has_value());
    }

    void press(Point at) {
        static_cast<void>(
            router.route(coil::core::PointerDown{.window = {}, .pointer = {}, .position = at}));
    }

    void move(Point to) {
        static_cast<void>(
            router.route(coil::core::PointerMove{.window = {}, .pointer = {}, .position = to}));
        layOut();
    }

    void release(Point at) {
        static_cast<void>(
            router.route(coil::core::PointerUp{.window = {}, .pointer = {}, .position = at}));
        layOut();
    }

    void click(Point at) {
        press(at);
        release(at);
    }

    /// The left edge and the width of the cell in the first row that is child `place`.
    [[nodiscard]] Point cell(std::size_t place) const {
        const Widget* const row = table->rows().widgetOf(0);
        if (row == nullptr || place >= row->childCount()) {
            return {};
        }
        const coil::foundation::Rect area = row->childAt(place).bounds();
        return {.x = area.left(), .y = area.size.width};
    }
};

TEST(TableView, CellsSitUnderTheirTitlesAndTheLastColumnFillsTheRest) {
    const Harness h;
    EXPECT_EQ(h.table->titleBounds(2).left(), 160.0F);
    EXPECT_EQ(h.table->titleBounds(2).right(), 400.0F);
    EXPECT_EQ(h.cell(0), (Point{.x = 8.0F, .y = 84.0F}));
    EXPECT_EQ(h.cell(1), (Point{.x = 168.0F, .y = 400.0F - 160.0F - 12.0F - 16.0F}))
        << "less the scroll bar and the padding";
    EXPECT_EQ(h.table->rows().itemBounds(0).top(), 24.0F);
    EXPECT_EQ(h.table->rows().widgetOf(5), nullptr);
}

TEST(TableView, DraggingALineChangesTheColumnBeforeIt) {
    Harness h;
    h.press({.x = 101.0F, .y = 10.0F});
    h.move({.x = 131.0F, .y = 90.0F});
    EXPECT_EQ(h.table->columnWidth(0), 130.0F);
    EXPECT_EQ(h.cell(1).x, 198.0F) << "the cells follow";
    h.move({.x = -50.0F, .y = 10.0F});
    EXPECT_EQ(h.table->columnWidth(0), 40.0F) << "its minimum";
    h.release({.x = -50.0F, .y = 10.0F});
    h.move({.x = 200.0F, .y = 10.0F});
    EXPECT_EQ(h.table->columnWidth(0), 40.0F);
    EXPECT_TRUE(h.sorts.empty());
}

TEST(TableView, TheCursorShowsWhereALineCanBeDragged) {
    const Harness h;
    Widget* const at = h.table->findWidgetAt({.x = 98.0F, .y = 10.0F});
    ASSERT_NE(at, nullptr);
    const Widget* const header = at->parent() == h.table.get() ? at : at->parent();
    EXPECT_EQ(header->cursor({.x = 98.0F, .y = 10.0F}), CursorShape::ResizeHorizontal);
    EXPECT_EQ(header->cursor({.x = 50.0F, .y = 10.0F}), std::nullopt);
    EXPECT_EQ(header->cursor({.x = 399.0F, .y = 10.0F}), std::nullopt) << "the table's own edge";
}

TEST(TableView, AClickOnATitleSortsAndTheNextReverses) {
    Harness h;
    h.click({.x = 30.0F, .y = 10.0F});
    h.click({.x = 30.0F, .y = 10.0F});
    h.click({.x = 200.0F, .y = 10.0F});
    EXPECT_EQ(h.sorts, (std::vector<TableSort>{{.column = 0, .descending = false},
                                               {.column = 0, .descending = true},
                                               {.column = 2, .descending = false}}));
    EXPECT_EQ(h.table->sort(), (TableSort{.column = 2}));
    h.click({.x = 130.0F, .y = 10.0F});
    EXPECT_EQ(h.sorts.size(), 3U) << "not a sortable column";
    h.press({.x = 30.0F, .y = 10.0F});
    h.release({.x = 30.0F, .y = 60.0F});
    EXPECT_EQ(h.sorts.size(), 3U) << "released elsewhere";
}

TEST(TableView, APressOnACellSelectsItsRow) {
    Harness h;
    h.click({.x = 12.0F, .y = 24.0F + 45.0F});
    EXPECT_EQ(h.table->rows().selection().ids(), (std::vector<ItemId>{{.value = 2}}));
}

} // namespace
