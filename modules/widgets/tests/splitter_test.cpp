// Splitter: two panes and a draggable divider, with minimums, nesting and hover (ADR-0020 slice 4).
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/widgets/splitter.hpp>

#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::AutomationRole;
using coil::core::IntentRouter;
using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::UiContext;
using coil::core::Widget;
using coil::core::WidgetHandle;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::BoxConstraints;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::platform::CursorShape;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawCommand;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::Paint;
using coil::widgets::PaneMinimums;
using coil::widgets::SplitAxis;
using coil::widgets::Splitter;
using coil::widgets::SplitterStyle;

constexpr WindowId kWindow{.value = 1};
constexpr PointerId kMouse{.value = 1};
/// The root's size: with the default 6-DIP divider, 200 DIPs are left to share across.
constexpr Size kRootSize{.width = 206.0F, .height = 106.0F};

/// A widget that draws nothing and handles nothing: the panes and the root.
class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// A root holding one splitter of two Boxes, laid out at kRootSize, with a router.
struct Harness {
    explicit Harness(SplitAxis axis = SplitAxis::Horizontal) {
        auto made = Splitter::create(context, axis, std::make_unique<Box>(context),
                                     std::make_unique<Box>(context));
        splitter = &root.addChild(std::move(made));
        splitter->setOnFractionChanged([this](float fraction) { reported.push_back(fraction); });
        relayout();
    }

    void relayout() { EXPECT_TRUE(layoutRoot(root, kRootSize).has_value()); }

    void down(Point at, PointerButton which = PointerButton::Primary) {
        static_cast<void>(router.route(
            PointerDown{.window = kWindow, .pointer = kMouse, .button = which, .position = at}));
    }

    void up(Point at) {
        static_cast<void>(router.route(PointerUp{.window = kWindow,
                                                 .pointer = kMouse,
                                                 .button = PointerButton::Primary,
                                                 .position = at}));
    }

    void move(Point at) {
        static_cast<void>(
            router.route(PointerMove{.window = kWindow, .pointer = kMouse, .position = at}));
    }

    /// The divider's colour from a fresh paint (the only FillRect the tree draws).
    [[nodiscard]] std::optional<Paint> dividerPaint() const {
        DrawList list;
        root.paintTree(list);
        std::optional<Paint> paint;
        for (const DrawCommand& command : list.commands()) {
            if (const auto* fill = std::get_if<FillRect>(&command)) {
                paint = fill->paint;
            }
        }
        return paint;
    }

    UiContext context;
    Box root{context};
    Splitter* splitter = nullptr;
    IntentRouter router{context, root.handle()};
    std::vector<float> reported;
};

TEST(Splitter, HorizontalSharesTheWidthAroundTheDivider) {
    const Harness h;
    EXPECT_EQ(h.splitter->first().bounds(), rect(0, 0, 100, 106));
    EXPECT_EQ(h.splitter->dividerBounds(), rect(100, 0, 6, 106));
    EXPECT_EQ(h.splitter->second().bounds(), rect(106, 0, 100, 106));
    EXPECT_EQ(h.splitter->bounds(), rect(0, 0, 206, 106));
}

TEST(Splitter, VerticalStacksThePanes) {
    Harness h{SplitAxis::Vertical};
    h.splitter->setFraction(0.25F);
    h.relayout();
    EXPECT_EQ(h.splitter->first().bounds(), rect(0, 0, 206, 25));
    EXPECT_EQ(h.splitter->dividerBounds(), rect(0, 25, 206, 6));
    EXPECT_EQ(h.splitter->second().bounds(), rect(0, 31, 206, 75));
}

TEST(Splitter, ThePaneSizeIsRoundedAndKeptWithinTheMinimums) {
    Harness h;
    h.splitter->setFraction(0.3333F); // 66.66 rounds to 67
    h.relayout();
    EXPECT_EQ(h.splitter->first().bounds().size.width, 67.0F);

    h.splitter->setMinimums(PaneMinimums{.first = 50.0F, .second = 40.0F});
    h.splitter->setFraction(0.1F);
    h.relayout();
    EXPECT_EQ(h.splitter->first().bounds().size.width, 50.0F);
    h.splitter->setFraction(0.95F);
    h.relayout();
    EXPECT_EQ(h.splitter->second().bounds().size.width, 40.0F);

    // Too little room for both: the first pane's minimum wins.
    h.splitter->setMinimums(PaneMinimums{.first = 150.0F, .second = 150.0F});
    h.relayout();
    EXPECT_EQ(h.splitter->first().bounds().size.width, 150.0F);
    EXPECT_EQ(h.splitter->second().bounds().size.width, 50.0F);
}

TEST(Splitter, SetFractionClampsAndIgnoresNaN) {
    const Harness h;
    h.splitter->setFraction(1.5F);
    EXPECT_EQ(h.splitter->fraction(), 1.0F);
    h.splitter->setFraction(-0.5F);
    EXPECT_EQ(h.splitter->fraction(), 0.0F);
    h.splitter->setFraction(std::numeric_limits<float>::quiet_NaN());
    EXPECT_EQ(h.splitter->fraction(), 0.5F);
    h.splitter->setMinimums(
        PaneMinimums{.first = -3.0F, .second = std::numeric_limits<float>::quiet_NaN()});
    EXPECT_EQ(h.splitter->minimums().first, 0.0F);
    EXPECT_EQ(h.splitter->minimums().second, 0.0F);
    EXPECT_TRUE(h.reported.empty()); // setFraction does not report
}

TEST(Splitter, DraggingTheDividerMovesItAndReportsTheFraction) {
    Harness h;
    h.down(Point{.x = 103.0F, .y = 50.0F}); // grabbed 3 DIPs into the divider
    EXPECT_TRUE(h.splitter->isDragging());
    EXPECT_EQ(h.router.captor(kMouse), h.splitter->handle());

    h.move(Point{.x = 153.0F, .y = 10.0F}); // the divider now starts at 150
    EXPECT_EQ(h.reported, std::vector<float>{0.75F});
    h.relayout();
    EXPECT_EQ(h.splitter->dividerBounds(), rect(150, 0, 6, 106));

    h.up(Point{.x = 153.0F, .y = 10.0F});
    EXPECT_FALSE(h.splitter->isDragging());
    EXPECT_EQ(h.router.captor(kMouse), WidgetHandle{});
    EXPECT_EQ(h.splitter->fraction(), 0.75F);
}

TEST(Splitter, DraggingStopsAtTheMinimums) {
    Harness h;
    h.splitter->setMinimums(PaneMinimums{.first = 30.0F, .second = 20.0F});
    h.relayout();
    h.down(Point{.x = 100.0F, .y = 50.0F});
    h.move(Point{.x = -500.0F, .y = 50.0F}); // captured: moves outside still count
    h.relayout();
    EXPECT_EQ(h.splitter->first().bounds().size.width, 30.0F);
    h.move(Point{.x = 900.0F, .y = 50.0F});
    h.relayout();
    EXPECT_EQ(h.splitter->second().bounds().size.width, 20.0F);
    EXPECT_EQ(h.reported, (std::vector<float>{0.15F, 0.9F}));
}

TEST(Splitter, PressesOffTheDividerOrWithOtherButtonsDoNotDrag) {
    Harness h;
    h.down(Point{.x = 50.0F, .y = 50.0F}); // on the first pane
    EXPECT_FALSE(h.splitter->isDragging());
    h.up(Point{.x = 50.0F, .y = 50.0F});
    h.down(Point{.x = 102.0F, .y = 50.0F}, PointerButton::Secondary);
    EXPECT_FALSE(h.splitter->isDragging());
    h.move(Point{.x = 150.0F, .y = 50.0F});
    EXPECT_EQ(h.splitter->fraction(), 0.5F);
    EXPECT_TRUE(h.reported.empty());
}

TEST(Splitter, TheDividerShowsHoverAndDrag) {
    Harness h;
    const SplitterStyle style;
    EXPECT_EQ(h.dividerPaint(), std::optional<Paint>{style.divider});
    h.move(Point{.x = 104.0F, .y = 50.0F});
    EXPECT_TRUE(h.splitter->isDividerHovered());
    EXPECT_EQ(h.dividerPaint(), std::optional<Paint>{style.hovered});
    h.down(Point{.x = 104.0F, .y = 50.0F});
    EXPECT_EQ(h.dividerPaint(), std::optional<Paint>{style.dragging});
    h.up(Point{.x = 104.0F, .y = 50.0F});
    EXPECT_EQ(h.dividerPaint(), std::optional<Paint>{style.hovered});
    h.move(Point{.x = 20.0F, .y = 50.0F});
    EXPECT_FALSE(h.splitter->isDividerHovered());
    EXPECT_EQ(h.dividerPaint(), std::optional<Paint>{style.divider});
}

TEST(Splitter, TheDividerAndADragShowAResizeCursorAcrossTheSplit) {
    Harness h;
    h.move(Point{.x = 50.0F, .y = 50.0F}); // over the first pane
    EXPECT_EQ(h.router.cursor(), CursorShape::Arrow);
    h.move(Point{.x = 102.0F, .y = 50.0F});
    EXPECT_EQ(h.router.cursor(), CursorShape::ResizeHorizontal);
    h.down(Point{.x = 102.0F, .y = 50.0F});
    h.move(Point{.x = 20.0F, .y = 50.0F}); // dragging: off the divider, still resizing
    EXPECT_EQ(h.router.cursor(), CursorShape::ResizeHorizontal);
    h.up(Point{.x = 20.0F, .y = 50.0F});
    h.move(Point{.x = 150.0F, .y = 50.0F}); // over the second pane after the drag
    EXPECT_EQ(h.router.cursor(), CursorShape::Arrow);

    Harness stacked{SplitAxis::Vertical};
    stacked.move(Point{.x = 100.0F, .y = 52.0F});
    EXPECT_EQ(stacked.router.cursor(), CursorShape::ResizeVertical);
    EXPECT_EQ(stacked.splitter->cursor(Point{.x = 100.0F, .y = 10.0F}), std::nullopt);
}

TEST(Splitter, TheGrabAreaWidensTheDividerOverThePanesEdges) {
    Harness h;
    EXPECT_EQ(h.splitter->grabBounds(), rect(96, 0, 14, 106)); // 4 DIPs each side of 100-106
    EXPECT_EQ(h.root.findWidgetAt(Point{.x = 97.0F, .y = 50.0F}), h.splitter);
    EXPECT_EQ(h.root.findWidgetAt(Point{.x = 109.0F, .y = 50.0F}), h.splitter);
    EXPECT_EQ(h.root.findWidgetAt(Point{.x = 95.0F, .y = 50.0F}), &h.splitter->first());
    EXPECT_EQ(h.root.findWidgetAt(Point{.x = 110.0F, .y = 50.0F}), &h.splitter->second());

    h.move(Point{.x = 97.0F, .y = 50.0F});
    EXPECT_TRUE(h.splitter->isDividerHovered());
    EXPECT_EQ(h.router.cursor(), CursorShape::ResizeHorizontal);
    h.down(Point{.x = 97.0F, .y = 50.0F}); // 3 DIPs before the divider's start
    EXPECT_TRUE(h.splitter->isDragging());
    h.move(Point{.x = 147.0F, .y = 50.0F}); // keeps the grab offset: the divider starts at 150
    h.relayout();
    EXPECT_EQ(h.splitter->dividerBounds(), rect(150, 0, 6, 106));
    EXPECT_EQ(h.splitter->grabBounds(), rect(146, 0, 14, 106));

    const Harness stacked{SplitAxis::Vertical};
    EXPECT_EQ(stacked.splitter->grabBounds(), rect(0, 46, 206, 14));
}

TEST(Splitter, TheGrabAreaStaysInsideTheSplitterAndCanBeTurnedOff) {
    Harness h;
    h.splitter->setFraction(0.0F);
    h.relayout();
    EXPECT_EQ(h.splitter->grabBounds(), rect(0, 0, 10, 106)); // nothing before the content

    UiContext context;
    Box root{context};
    SplitterStyle style;
    style.grabMargin = 0.0F;
    Splitter& plain = root.addChild(Splitter::create(context, SplitAxis::Horizontal,
                                                     std::make_unique<Box>(context),
                                                     std::make_unique<Box>(context), style));
    ASSERT_TRUE(layoutRoot(root, kRootSize).has_value());
    EXPECT_EQ(plain.grabBounds(), plain.dividerBounds());
    EXPECT_EQ(root.findWidgetAt(Point{.x = 99.0F, .y = 50.0F}), &plain.first());
}

TEST(Splitter, NestedSplittersDragIndependently) {
    UiContext context;
    Box root{context};
    auto inner = Splitter::create(context, SplitAxis::Vertical, std::make_unique<Box>(context),
                                  std::make_unique<Box>(context));
    Splitter* const innerRaw = inner.get();
    Splitter& outer = root.addChild(Splitter::create(
        context, SplitAxis::Horizontal, std::make_unique<Box>(context), std::move(inner)));
    IntentRouter router{context, root.handle()};
    ASSERT_TRUE(layoutRoot(root, kRootSize).has_value());
    // The inner splitter fills the right pane (x 106-206); its divider is at y 50-56.
    EXPECT_EQ(innerRaw->dividerBounds(), rect(106, 50, 100, 6));

    static_cast<void>(router.route(PointerDown{
        .window = kWindow, .pointer = kMouse, .position = Point{.x = 150.0F, .y = 52.0F}}));
    static_cast<void>(router.route(PointerMove{
        .window = kWindow, .pointer = kMouse, .position = Point{.x = 10.0F, .y = 77.0F}}));
    ASSERT_TRUE(layoutRoot(root, kRootSize).has_value());
    EXPECT_EQ(innerRaw->dividerBounds(), rect(106, 75, 100, 6));
    EXPECT_EQ(outer.dividerBounds(), rect(100, 0, 6, 106));
    EXPECT_TRUE(innerRaw->isDragging());
    EXPECT_FALSE(outer.isDragging());
}

TEST(Splitter, MeasuresItsPanesOnAnUnboundedAxis) {
    UiContext context;
    auto first = std::make_unique<Box>(context);
    auto second = std::make_unique<Box>(context);
    ASSERT_TRUE(first->setModifiers(
        ModifierChain{}.then(coil::layout::size(Size{.width = 40.0F, .height = 30.0F}))));
    ASSERT_TRUE(second->setModifiers(
        ModifierChain{}.then(coil::layout::size(Size{.width = 50.0F, .height = 20.0F}))));
    auto splitter =
        Splitter::create(context, SplitAxis::Horizontal, std::move(first), std::move(second));
    EXPECT_EQ(splitter->measure(BoxConstraints::unbounded()),
              (Size{.width = 96.0F, .height = 30.0F}));
    const auto bounded = BoxConstraints::loose(Size{.width = 300.0F, .height = 200.0F});
    ASSERT_TRUE(bounded.has_value());
    EXPECT_EQ(splitter->measure(*bounded), (Size{.width = 300.0F, .height = 200.0F}));
}

TEST(Splitter, AutomationReportsTheFraction) {
    const Harness h;
    h.splitter->setFraction(0.25F);
    const auto node = h.splitter->automationSnapshot();
    EXPECT_EQ(node.info.role, AutomationRole::Group);
    EXPECT_EQ(node.info.value, coil::core::AutomationValue{0.25});
    EXPECT_EQ(node.children.size(), 2U);
}

} // namespace
