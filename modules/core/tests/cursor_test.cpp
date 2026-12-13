// SPEC-0051: the mouse cursor a widget tree wants, as worked out by the router.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/testing/recording_widget.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>

#include <gtest/gtest.h>

namespace {

using coil::core::Activate;
using coil::core::IntentRouter;
using coil::core::PointerDown;
using coil::core::Reply;
using coil::core::UiContext;
using coil::core::testing::addRecordingChild;
using coil::core::testing::DeliveryLog;
using coil::core::testing::pointerDown;
using coil::core::testing::pointerMove;
using coil::core::testing::pointerUp;
using coil::core::testing::RecordingWidget;
using coil::core::testing::scrollAt;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::layout::center;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::platform::CursorShape;
using coil::platform::PointerId;

constexpr PointerId kP1{.value = 1};
constexpr Point kOverA{.x = 100.0F, .y = 50.0F}; ///< Inside A (and so inside P and R).
constexpr Point kOverP{.x = 60.0F, .y = 50.0F};  ///< Inside P, outside A.
constexpr Point kOverR{.x = 5.0F, .y = 5.0F};    ///< Inside R only.
constexpr Point kOutside{.x = 500.0F, .y = 500.0F};

/// center() then size(width x height).
ModifierChain centered(float width, float height) {
    return ModifierChain{}.then(center()).then(
        coil::layout::size(Size{.width = width, .height = height}));
}

/// R (200 x 100) ⊃ P (centred 100 x 50) ⊃ A (centred 40 x 20), laid out, with a router on R.
/// Every widget handles every intent; none wants a cursor until a test says so.
struct Tree {
    Tree()
        : p{addRecordingChild(root, "P", log, centered(100.0F, 50.0F))}
        , a{addRecordingChild(p, "A", log, centered(40.0F, 20.0F))} {
        for (RecordingWidget* widget : {&root, &p, &a}) {
            widget->setDefaultReply(Reply::handled());
        }
        const Expected<void> laidOut = layoutRoot(root, Size{.width = 200.0F, .height = 100.0F});
        EXPECT_TRUE(laidOut.has_value()) << "layout failed";
    }

    /// Routes `intent` and returns the router's cursor afterwards.
    [[nodiscard]] CursorShape after(const coil::core::Intent& intent) {
        static_cast<void>(router.route(intent));
        return router.cursor();
    }

    UiContext ui;
    DeliveryLog log;
    RecordingWidget root{ui, "R", log};
    RecordingWidget& p;
    RecordingWidget& a;
    IntentRouter router{ui, root.handle()};
};

TEST(Cursor, CU3_ArrowBeforeAnyPointerIntent) {
    Tree tree;
    tree.root.setCursor(CursorShape::IBeam);
    EXPECT_EQ(tree.router.cursor(), CursorShape::Arrow);
}

TEST(Cursor, CU4_TheDeepestWidgetThatWantsAShapeWins) {
    Tree tree;
    tree.root.setCursor(CursorShape::Move);
    tree.p.setCursor(CursorShape::PointingHand);
    tree.a.setCursor(CursorShape::IBeam);
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverA)), CursorShape::IBeam);
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverP)), CursorShape::PointingHand);
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverR)), CursorShape::Move);
}

TEST(Cursor, CU5_NoShapeLeavesTheChoiceToTheParentAndArrowAtTheTop) {
    Tree tree;
    tree.p.setCursor(CursorShape::ResizeVertical);
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverA)), CursorShape::ResizeVertical);
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverR)), CursorShape::Arrow);
}

TEST(Cursor, CU6_NothingHitIsArrow) {
    Tree tree;
    tree.root.setCursor(CursorShape::Move);
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverR)), CursorShape::Move);
    EXPECT_EQ(tree.after(pointerMove(kP1, kOutside)), CursorShape::Arrow);
}

TEST(Cursor, CU7_TheCaptorKeepsItsShapeWhereverThePointerGoes) {
    Tree tree;
    tree.root.setCursor(CursorShape::IBeam);
    tree.a.setCursor(CursorShape::ResizeHorizontal);
    tree.a.setReply<PointerDown>(Reply::handled().capturePointer());
    EXPECT_EQ(tree.after(pointerDown(kP1, kOverA)), CursorShape::ResizeHorizontal);
    // Captured: the route is A's even over R or outside the tree.
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverR)), CursorShape::ResizeHorizontal);
    EXPECT_EQ(tree.after(pointerMove(kP1, kOutside)), CursorShape::ResizeHorizontal);
    static_cast<void>(tree.router.route(pointerUp(kP1, kOverR)));
    // Released: hit testing is back.
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverR)), CursorShape::IBeam);
}

TEST(Cursor, CU8_AskedAfterDelivery) {
    Tree tree;
    // A wants a shape only once the press has reached it.
    tree.a.setAction<PointerDown>([&tree] { tree.a.setCursor(CursorShape::Move); });
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverA)), CursorShape::Arrow);
    EXPECT_EQ(tree.after(pointerDown(kP1, kOverA)), CursorShape::Move);
}

TEST(Cursor, CU9_AWidgetDestroyedDuringDeliveryIsSkipped) {
    Tree tree;
    tree.p.setCursor(CursorShape::PointingHand);
    tree.a.setCursor(CursorShape::IBeam);
    tree.a.setAction<PointerDown>([&tree] { tree.p.removeChild(tree.a); });
    EXPECT_EQ(tree.after(pointerDown(kP1, kOverA)), CursorShape::PointingHand);
}

TEST(Cursor, CU10_KeyboardIntentsKeepTheShapeAndScrollsUpdateIt) {
    Tree tree;
    tree.a.setCursor(CursorShape::IBeam);
    tree.p.setCursor(CursorShape::Move);
    EXPECT_EQ(tree.after(pointerMove(kP1, kOverA)), CursorShape::IBeam);
    EXPECT_EQ(tree.after(Activate{}), CursorShape::IBeam);
    EXPECT_EQ(tree.after(scrollAt(kOverP)), CursorShape::Move);
}

} // namespace
