// Layout panels: where rows, columns, grids, wrapping lines and switchers put their children.
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/widgets/panels.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace {

using coil::core::UiContext;
using coil::core::Visibility;
using coil::core::Widget;
using coil::foundation::ErrorCode;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::BoxConstraints;
using coil::layout::CrossAxisAlignment;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::widgets::GridColumn;
using coil::widgets::GridPanel;
using coil::widgets::makeColumn;
using coil::widgets::makeRow;
using coil::widgets::Panel;
using coil::widgets::Switcher;
using coil::widgets::WrapPanel;

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// Adds a child that asks for `width` x `height`, with `weight` if it is not 0.
Panel& addBox(Widget& parent, float width, float height, float weight = 0.0F) {
    Panel& box = parent.addChild(std::make_unique<Panel>(parent.context()));
    ModifierChain chain =
        ModifierChain{}.then(coil::layout::size({.width = width, .height = height}));
    if (weight > 0.0F) {
        chain = std::move(chain).then(coil::layout::weight(weight));
    }
    EXPECT_TRUE(box.setModifiers(std::move(chain)).has_value());
    return box;
}

std::unique_ptr<Panel> square(UiContext& context, float side) {
    auto made = std::make_unique<Panel>(context);
    EXPECT_TRUE(made->setModifiers(
                        ModifierChain{}.then(coil::layout::size({.width = side, .height = side})))
                    .has_value());
    return made;
}

std::vector<Rect> places(const Widget& parent) {
    std::vector<Rect> all;
    all.reserve(parent.childCount());
    for (std::size_t index = 0; index < parent.childCount(); ++index) {
        all.push_back(parent.childAt(index).bounds());
    }
    return all;
}

void layOut(Widget& root, float width, float height) {
    EXPECT_TRUE(layoutRoot(root, {.width = width, .height = height}).has_value());
}

TEST(LinearPanel, SharesTheRestByWeightAndClosesCollapsedGaps) {
    UiContext context;
    const auto row = makeRow(context, {.spacing = 10.0F, .crossAxis = CrossAxisAlignment::Stretch});
    addBox(*row, 20.0F, 10.0F);
    Panel& middle = addBox(*row, 30.0F, 10.0F);
    addBox(*row, 1.0F, 10.0F, 1.0F);
    layOut(*row, 200.0F, 40.0F);
    EXPECT_EQ(places(*row),
              (std::vector<Rect>{rect(0, 0, 20, 40), rect(30, 0, 30, 40), rect(70, 0, 130, 40)}));
    middle.setVisibility(Visibility::Collapsed);
    layOut(*row, 200.0F, 40.0F);
    EXPECT_EQ(row->childAt(2).bounds(), rect(30, 0, 170, 40));
}

TEST(LinearPanel, AColumnGoesDownAndRejectsBadOptions) {
    UiContext context;
    const auto column = makeColumn(context, {.spacing = 5.0F});
    addBox(*column, 20.0F, 10.0F);
    addBox(*column, 30.0F, 10.0F);
    EXPECT_EQ(column->measure(BoxConstraints::unbounded()), (Size{.width = 30, .height = 25}));
    layOut(*column, 100.0F, 100.0F);
    EXPECT_EQ(column->childAt(1).bounds(), rect(0, 15, 30, 10));
    EXPECT_EQ(column->setOptions({.spacing = -1.0F}).error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(column->options().spacing, 5.0F);
}

TEST(GridPanel, SizesColumnsByKindAndRowsByTheirHighestCell) {
    UiContext context;
    const auto grid = GridPanel::create(context, {.columns = {{},
                                                              GridColumn::fixed(50.0F),
                                                              GridColumn::share(1.0F),
                                                              GridColumn::share(3.0F)},
                                                  .columnSpacing = 10.0F,
                                                  .rowSpacing = 4.0F})
                          .value_or(nullptr);
    ASSERT_NE(grid, nullptr);
    for (const float height : {10.0F, 12.0F, 8.0F, 6.0F}) {
        addBox(*grid, 20.0F, height);
    }
    addBox(*grid, 40.0F, 9.0F);
    EXPECT_EQ(grid->measure(
                  BoxConstraints::loose({.width = 200, .height = 500}).value_or(BoxConstraints{})),
              (Size{.width = 200, .height = 25}));
    layOut(*grid, 200.0F, 500.0F);
    // 200 less 40 (widest content), 50 and 30 of spacing leaves 80, shared 1 to 3.
    EXPECT_EQ(places(*grid),
              (std::vector<Rect>{rect(0, 0, 40, 12), rect(50, 0, 50, 12), rect(110, 0, 20, 12),
                                 rect(140, 0, 60, 12), rect(0, 16, 40, 9)}));
}

TEST(GridPanel, ACollapsedChildGivesUpItsCellAHiddenOneDoesNot) {
    UiContext context;
    const auto grid = GridPanel::create(context, {.columns = {{}, {}}}).value_or(nullptr);
    ASSERT_NE(grid, nullptr);
    Panel& first = addBox(*grid, 10.0F, 10.0F);
    const Panel& second = addBox(*grid, 20.0F, 10.0F);
    first.setVisibility(Visibility::Hidden);
    layOut(*grid, 100.0F, 100.0F);
    EXPECT_EQ(second.bounds().left(), 10.0F);
    first.setVisibility(Visibility::Collapsed);
    layOut(*grid, 100.0F, 100.0F);
    EXPECT_EQ(second.bounds().left(), 0.0F);
}

TEST(GridPanel, RejectsOptionsThatMeanNothing) {
    UiContext context;
    const float infinite = std::numeric_limits<float>::infinity();
    for (const coil::widgets::GridOptions& options :
         std::vector<coil::widgets::GridOptions>{{.columns = {}},
                                                 {.columns = {GridColumn::share(0.0F)}},
                                                 {.columns = {GridColumn::fixed(-1.0F)}},
                                                 {.columns = {{}}, .columnSpacing = infinite},
                                                 {.columns = {{}}, .rowSpacing = -1.0F}}) {
        const auto grid = GridPanel::create(context, options);
        ASSERT_FALSE(grid.has_value());
        EXPECT_EQ(grid.error().code(), ErrorCode::InvalidArgument);
    }
}

TEST(WrapPanel, StartsANewLineWhenTheWidthRunsOut) {
    UiContext context;
    WrapPanel panel{context, 10.0F, 5.0F};
    addBox(panel, 40.0F, 10.0F);
    addBox(panel, 50.0F, 20.0F);
    addBox(panel, 40.0F, 10.0F);
    addBox(panel, 300.0F, 10.0F);
    layOut(panel, 100.0F, 200.0F);
    // The first two fit exactly; the last one is too wide for any line and is cut to the width.
    EXPECT_EQ(places(panel), (std::vector<Rect>{rect(0, 0, 40, 10), rect(50, 0, 50, 20),
                                                rect(0, 25, 40, 10), rect(0, 40, 100, 10)}));
    EXPECT_EQ(panel.measure(BoxConstraints::unbounded()), (Size{.width = 460, .height = 20}))
        << "one line when nothing limits it";
}

TEST(ScaleBox, GivesItsChildrenTheRoomThereIsAtTheirSize) {
    UiContext context;
    coil::widgets::ScaleBox box{context};
    const Panel& child = addBox(box, 30.0F, 10.0F);
    box.setScale(2.0F);
    const auto loose = BoxConstraints::create(0.0F, 100.0F, 0.0F, coil::layout::kUnbounded)
                           .value_or(BoxConstraints{});
    EXPECT_EQ(box.measure(loose), (Size{.width = 60.0F, .height = 20.0F}));
    layOut(box, 200.0F, 80.0F);
    EXPECT_EQ(child.bounds(), rect(0.0F, 0.0F, 100.0F, 40.0F));
    EXPECT_EQ(child.toRoot(child.bounds()), rect(0.0F, 0.0F, 200.0F, 80.0F));
}

TEST(Switcher, ShowsOnePageAndTakesItsSize) {
    UiContext context;
    Switcher switcher{context};
    switcher.addPage(square(context, 10.0F));
    switcher.addPage(square(context, 20.0F));
    EXPECT_EQ(switcher.measure(BoxConstraints::unbounded()), (Size{.width = 10, .height = 10}));
    switcher.show(1);
    EXPECT_EQ(switcher.shown(), 1U);
    EXPECT_FALSE(switcher.childAt(0).isVisible());
    EXPECT_TRUE(switcher.childAt(1).isVisible());
    EXPECT_EQ(switcher.measure(BoxConstraints::unbounded()), (Size{.width = 20, .height = 20}));
}

TEST(Panel, IsHitOnlyWhereItDraws) {
    UiContext context;
    Panel root{context};
    layOut(root, 50.0F, 50.0F);
    const Point inside{.x = 5.0F, .y = 5.0F};
    EXPECT_EQ(root.findWidgetAt(inside), nullptr);
    root.setStyle({.background = coil::render::Color::fromHex(0x112233FFU)});
    EXPECT_EQ(root.findWidgetAt(inside), &root);
    coil::render::DrawList list;
    root.paintTree(list);
    EXPECT_EQ(list.commands().size(), 3U) << "a clip around one background";
}

} // namespace
