// ScrollView and ScrollBar: what is in view, what the wheel and the bars do, and where it ends.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/scroll_view.hpp>

#include <gtest/gtest.h>

#include <memory>

namespace {

using coil::core::IntentRouter;
using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::Scroll;
using coil::core::UiContext;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::BoxConstraints;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::platform::PointerId;
using coil::widgets::Panel;
using coil::widgets::ScrollAxes;
using coil::widgets::ScrollBar;
using coil::widgets::ScrollView;
using coil::widgets::ScrollViewStyle;

constexpr PointerId kMouse{.value = 1};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

std::unique_ptr<Panel> box(UiContext& context, Size size) {
    auto made = std::make_unique<Panel>(
        context, coil::widgets::PanelStyle{.background = coil::render::Color::fromHex(0xFFU)});
    EXPECT_TRUE(made->setModifiers(ModifierChain{}.then(coil::layout::size(size))).has_value());
    return made;
}

/// A scroll view of 112 x 100 (100 x 100 beside a bar) with a 10-DIP wheel step, in a router.
struct Harness {
    UiContext context;
    ScrollView view;
    Panel& content;
    IntentRouter router{context, view.handle()};

    explicit Harness(Size size, ScrollAxes axes = ScrollAxes::Vertical)
        : view{context, ScrollViewStyle{.axes = axes, .bar = {}, .step = 10.0F}}
        , content{view.setContent(box(context, size))} {
        layOut();
    }

    void layOut() {
        EXPECT_TRUE(layoutRoot(view, {.width = 112.0F, .height = 100.0F}).has_value());
    }

    bool wheel(float x, float y) {
        const bool handled =
            router
                .route(Scroll{
                    .window = {}, .position = {.x = 5.0F, .y = 5.0F}, .deltaX = x, .deltaY = y})
                .isHandled();
        layOut();
        return handled;
    }

    /// Presses at `from`, moves to `to` and releases there.
    void drag(Point from, Point to) {
        static_cast<void>(router.route(
            PointerDown{.window = {}, .pointer = kMouse, .position = from, .modifiers = {}}));
        layOut();
        static_cast<void>(
            router.route(PointerMove{.window = {}, .pointer = kMouse, .position = to}));
        layOut();
        static_cast<void>(router.route(PointerUp{.window = {}, .pointer = kMouse, .position = to}));
        layOut();
    }
};

TEST(ScrollView, ContentThatFitsHasNoBarsAndFillsTheView) {
    Harness h{{.width = 20.0F, .height = 50.0F}};
    EXPECT_EQ(h.view.viewBounds(), rect(0, 0, 112, 100));
    EXPECT_EQ(h.content.bounds(), rect(0, 0, 112, 100));
    EXPECT_FALSE(h.wheel(0.0F, -1.0F)) << "there is nowhere to go";
}

TEST(ScrollView, TheWheelMovesTheContentUpToItsEnds) {
    Harness h{{.width = 20.0F, .height = 115.0F}};
    EXPECT_EQ(h.view.viewBounds(), rect(0, 0, 100, 100));
    EXPECT_EQ(h.content.bounds(), rect(0, 0, 100, 115));
    EXPECT_TRUE(h.wheel(0.0F, -1.0F));
    EXPECT_EQ(h.content.bounds().top(), -10.0F);
    EXPECT_TRUE(h.wheel(0.0F, -1.0F));
    EXPECT_EQ(h.content.bounds().top(), -15.0F);
    EXPECT_FALSE(h.wheel(0.0F, -1.0F)) << "at the end the wheel belongs to whatever is around";
    EXPECT_TRUE(h.wheel(0.0F, 5.0F));
    EXPECT_EQ(h.view.offset(), (Point{}));
}

TEST(ScrollView, NothingOutsideTheViewIsHit) {
    Harness h{{.width = 20.0F, .height = 500.0F}};
    EXPECT_EQ(h.view.findWidgetAt({.x = 50.0F, .y = 99.0F}), &h.content);
    EXPECT_NE(h.view.findWidgetAt({.x = 105.0F, .y = 50.0F}), &h.content) << "that is the bar";
}

TEST(ScrollView, OneBarCanMakeTheOtherNecessary) {
    // 105 wide fits in 112, but not beside the vertical bar.
    Harness h{{.width = 105.0F, .height = 150.0F}, ScrollAxes::Both};
    EXPECT_EQ(h.view.viewBounds(), rect(0, 0, 100, 88));
    EXPECT_EQ(h.view.maxOffset(), (Point{.x = 5.0F, .y = 62.0F}));
    EXPECT_TRUE(h.wheel(1.0F, 0.0F));
    EXPECT_EQ(h.view.offset(), (Point{.x = 5.0F, .y = 0.0F}));
}

TEST(ScrollView, DraggingTheThumbAndPressingBesideItScroll) {
    Harness h{{.width = 20.0F, .height = 400.0F}};
    // The thumb is 25 of the 100-DIP track, so 75 DIPs of track stand for 300 of content.
    h.drag({.x = 106.0F, .y = 10.0F}, {.x = 106.0F, .y = 35.0F});
    EXPECT_FLOAT_EQ(h.view.offset().y, 100.0F);
    h.drag({.x = 106.0F, .y = 95.0F}, {.x = 106.0F, .y = 95.0F});
    EXPECT_FLOAT_EQ(h.view.offset().y, 200.0F) << "a press below the thumb moves one view";
    h.drag({.x = 106.0F, .y = 2.0F}, {.x = 106.0F, .y = 2.0F});
    EXPECT_FLOAT_EQ(h.view.offset().y, 100.0F);
    h.drag({.x = 106.0F, .y = 30.0F}, {.x = 106.0F, .y = 900.0F});
    EXPECT_FLOAT_EQ(h.view.offset().y, 300.0F);
}

TEST(ScrollView, RevealMovesAsLittleAsNeeded) {
    Harness h{{.width = 20.0F, .height = 400.0F}};
    const auto offsetAfter = [&h](Rect area) {
        h.view.reveal(area);
        h.layOut();
        return h.view.offset().y;
    };
    EXPECT_EQ(offsetAfter(rect(0, 20, 10, 10)), 0.0F) << "already in view";
    EXPECT_EQ(offsetAfter(rect(0, 120, 10, 10)), 30.0F);
    EXPECT_EQ(offsetAfter(rect(0, -20, 10, 10)), 10.0F);
    EXPECT_EQ(offsetAfter(rect(0, 50, 10, 200)), 60.0F) << "too large: its start shows";
}

TEST(ScrollView, ShrinkingOrReplacedContentMovesTheViewBack) {
    Harness h{{.width = 20.0F, .height = 400.0F}};
    h.view.scrollTo({.x = 0.0F, .y = 300.0F});
    ASSERT_TRUE(h.content
                    .setModifiers(ModifierChain{}.then(
                        coil::layout::size({.width = 20.0F, .height = 150.0F})))
                    .has_value());
    h.layOut();
    EXPECT_EQ(h.view.offset().y, 50.0F);
    h.view.setContent(box(h.context, {.width = 20.0F, .height = 400.0F}));
    h.layOut();
    EXPECT_EQ(h.view.offset().y, 0.0F);
}

TEST(ScrollView, AsksForItsContentsSize) {
    Harness h{{.width = 20.0F, .height = 400.0F}};
    EXPECT_EQ(h.view.measure(BoxConstraints::unbounded()),
              (Size{.width = 20.0F, .height = 400.0F}));
    EXPECT_EQ(
        h.view.measure(
            BoxConstraints::loose({.width = 50.0F, .height = 60.0F}).value_or(BoxConstraints{})),
        (Size{.width = 20.0F, .height = 60.0F}));
}

TEST(ScrollBar, KeepsItsThumbLargeEnoughToGrab) {
    UiContext context;
    ScrollBar bar{context, coil::layout::Axis::Vertical};
    ASSERT_TRUE(layoutRoot(bar, {.width = 12.0F, .height = 100.0F}).has_value());
    bar.setRange(100000.0F, 100.0F, 99900.0F);
    EXPECT_EQ(bar.thumbBounds(), rect(3, 76, 6, 24));
    bar.setRange(50.0F, 100.0F, 0.0F);
    EXPECT_EQ(bar.thumbBounds().size, (Size{}));
}

} // namespace
