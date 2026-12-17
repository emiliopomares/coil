// CurveEditor: keys made, dragged, moved with the keyboard and removed; slopes; the view.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/curve.hpp>
#include <coil/widgets/curve_editor.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

namespace {

using coil::core::EditAction;
using coil::core::NavigationDirection;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::platform::PointerButton;
using coil::widgets::Curve;
using coil::widgets::CurveEditor;
using coil::widgets::CurveEditorStyle;
using coil::widgets::CurveKey;
using coil::widgets::CurveShape;
using coil::widgets::CurveView;

constexpr coil::platform::WindowId kWindow{.value = 1};
constexpr coil::platform::PointerId kMouse{.value = 1};
constexpr double kNear = 1.0E-4;

class Box final : public coil::core::Widget {
public:
    explicit Box(coil::core::UiContext& ui)
        : Widget(ui) {}
};

[[nodiscard]] Curve diagonal(CurveShape shape) {
    return Curve{{{.x = 0.0, .y = 0.0, .shape = shape, .slope = {}},
                  {.x = 1.0, .y = 1.0, .shape = shape, .slope = {}}}};
}

/// 0 to 1 both ways, in 200 x 100 DIPs: 0.1 is 20 DIPs across and 10 upwards.
struct Harness {
    explicit Harness(Curve curve) {
        CurveEditorStyle style;
        style.text = {.font = engine.addFont({}), .size = 10.0F};
        style.padding = 0.0F;
        editor =
            &root.addChild(std::make_unique<CurveEditor>(context, engine, std::move(curve), style));
        editor->setView({});
        editor->setRanges({.min = 0.0, .max = 1.0}, {.min = 0.0, .max = 1.0});
        editor->setOnChange([this](const Curve&) { ++changes; });
        editor->setOnCommit([this](const Curve&) { ++commits; });
        EXPECT_TRUE(coil::layout::layoutRoot(root, Size{.width = 200.0F, .height = 100.0F}));
    }

    void press(Point at, PointerButton button = PointerButton::Primary) {
        static_cast<void>(router.route(coil::core::PointerDown{
            .window = kWindow, .pointer = kMouse, .button = button, .position = at}));
    }

    void move(Point at) {
        static_cast<void>(router.route(
            coil::core::PointerMove{.window = kWindow, .pointer = kMouse, .position = at}));
    }

    void release(Point at, PointerButton button = PointerButton::Primary) {
        static_cast<void>(router.route(coil::core::PointerUp{
            .window = kWindow, .pointer = kMouse, .button = button, .position = at}));
    }

    void drag(Point from, Point to, PointerButton button = PointerButton::Primary) {
        press(from, button);
        move(to);
        release(to, button);
    }

    void escape() { static_cast<void>(router.route(coil::core::Cancel{.window = kWindow})); }

    void navigate(NavigationDirection direction) {
        static_cast<void>(
            router.route(coil::core::Navigate{.window = kWindow, .direction = direction}));
    }

    void erase() {
        static_cast<void>(
            router.route(coil::core::Edit{.window = kWindow, .action = EditAction::DeleteRight}));
    }

    void wheel(Point at) {
        static_cast<void>(router.route(
            coil::core::Scroll{.window = kWindow, .position = at, .deltaX = 0.0F, .deltaY = 2.0F}));
    }

    [[nodiscard]] const CurveKey& key(std::size_t index) const {
        return editor->curve().keys().at(index);
    }

    void expectKey(std::size_t index, double x, double y) const {
        EXPECT_NEAR(key(index).x, x, kNear);
        EXPECT_NEAR(key(index).y, y, kNear);
    }

    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    Box root{context};
    CurveEditor* editor = nullptr;
    coil::core::IntentRouter router{context, root.handle()};
    int changes = 0;
    int commits = 0;
};

TEST(CurveEditor, APressOnTheLineAddsAKeyAndDragsIt) {
    Harness h{diagonal(CurveShape::Straight)};
    h.press({.x = 100.0F, .y = 50.0F});
    ASSERT_EQ(h.editor->curve().keys().size(), 3U);
    EXPECT_EQ(h.editor->selected(), 1U);
    h.expectKey(1, 0.5, 0.5);
    EXPECT_EQ(h.key(1).shape, CurveShape::Straight) << "as the stretch it divides";
    h.move({.x = 120.0F, .y = 20.0F});
    EXPECT_EQ(h.commits, 0);
    h.release({.x = 120.0F, .y = 20.0F});
    h.expectKey(1, 0.6, 0.8);
    EXPECT_EQ(h.changes, 2);
    EXPECT_EQ(h.commits, 1);
}

TEST(CurveEditor, APressElsewhereOnlyClearsTheSelection) {
    Harness h{diagonal(CurveShape::Straight)};
    h.editor->select(0);
    h.drag({.x = 150.0F, .y = 90.0F}, {.x = 100.0F, .y = 50.0F});
    EXPECT_EQ(h.editor->selected(), std::nullopt);
    EXPECT_EQ(h.editor->curve(), diagonal(CurveShape::Straight));
    EXPECT_EQ(h.changes + h.commits, 0);
}

TEST(CurveEditor, AKeyStaysBetweenItsNeighboursAndInTheRanges) {
    Harness h{diagonal(CurveShape::Straight)};
    h.drag({.x = 100.0F, .y = 50.0F}, {.x = 900.0F, .y = -300.0F});
    EXPECT_LT(h.key(1).x, 1.0);
    EXPECT_GT(h.key(1).x, 0.99);
    EXPECT_DOUBLE_EQ(h.key(1).y, 1.0);
    h.drag({.x = 1.0F, .y = 99.0F}, {.x = -50.0F, .y = 150.0F});
    EXPECT_EQ(h.editor->selected(), 0U);
    h.expectKey(0, 0.0, 0.0);
}

TEST(CurveEditor, EscapeOrDisablingDuringADragGoesBack) {
    Harness h{diagonal(CurveShape::Smooth)};
    const Curve before = h.editor->curve();
    h.press({.x = 100.0F, .y = 50.0F});
    h.move({.x = 120.0F, .y = 20.0F});
    h.escape();
    EXPECT_EQ(h.editor->curve(), before);
    EXPECT_EQ(h.editor->selected(), std::nullopt) << "its key is gone";
    h.release({.x = 120.0F, .y = 20.0F});
    h.press({.x = 1.0F, .y = 99.0F});
    h.move({.x = 20.0F, .y = 20.0F});
    EXPECT_NE(h.editor->curve(), before);
    h.editor->setEnabled(false);
    EXPECT_EQ(h.editor->curve(), before);
    EXPECT_EQ(h.commits, 0);
}

TEST(CurveEditor, TheHandlesOfTheSelectedKeySetItsSlope) {
    Harness h{diagonal(CurveShape::Smooth)};
    EXPECT_EQ(h.editor->handle(true), std::nullopt) << "nothing is selected";
    h.editor->select(0);
    EXPECT_EQ(h.editor->handle(false), std::nullopt) << "nothing is before the first key";
    const std::optional<Point> end = h.editor->handle(true);
    ASSERT_TRUE(end.has_value());
    // From (0, 0) to (0.2, 0.6).
    h.drag(end.value_or(Point{}), {.x = 40.0F, .y = 40.0F});
    EXPECT_NEAR(h.key(0).slope.value_or(0.0), 3.0, kNear);
    h.expectKey(0, 0.0, 0.0);
    EXPECT_EQ(h.commits, 1);
}

TEST(CurveEditor, StraightStretchesHaveNoHandles) {
    const Harness h{diagonal(CurveShape::Straight)};
    h.editor->select(0);
    EXPECT_EQ(h.editor->handle(true), std::nullopt);
}

TEST(CurveEditor, TheKeyboardMovesAndRemovesTheSelectedKey) {
    Harness h{diagonal(CurveShape::Straight)};
    h.drag({.x = 100.0F, .y = 50.0F}, {.x = 100.0F, .y = 50.0F});
    h.navigate(NavigationDirection::Right);
    h.navigate(NavigationDirection::Down);
    h.expectKey(1, 0.51, 0.49);
    EXPECT_EQ(h.commits, 3);
    h.erase();
    EXPECT_EQ(h.editor->curve(), diagonal(CurveShape::Straight));
    EXPECT_EQ(h.editor->selected(), std::nullopt);
    h.editor->select(0);
    h.erase();
    h.editor->select(0);
    h.erase();
    EXPECT_EQ(h.editor->curve().keys().size(), 1U) << "the last one stays";
}

TEST(CurveEditor, TheWheelZoomsAroundThePointerAndAMiddleDragMovesTheView) {
    Harness h{diagonal(CurveShape::Straight)};
    constexpr Point kAt{.x = 50.0F, .y = 25.0F};
    h.wheel(kAt);
    EXPECT_NEAR(h.editor->view().right - h.editor->view().left, 0.81, kNear);
    EXPECT_NEAR(h.editor->xAt(kAt.x), 0.25, kNear);
    EXPECT_NEAR(h.editor->yAt(kAt.y), 0.75, kNear);
    h.drag(kAt, {.x = 70.0F, .y = 45.0F}, PointerButton::Middle);
    EXPECT_NEAR(h.editor->xAt(70.0F), 0.25, kNear);
    EXPECT_NEAR(h.editor->yAt(45.0F), 0.75, kNear);
    EXPECT_EQ(h.changes, 0);

    h.editor->setView({});
    h.editor->setViewLocked(true);
    h.wheel(kAt);
    h.drag(kAt, {.x = 70.0F, .y = 45.0F}, PointerButton::Middle);
    EXPECT_EQ(h.editor->view(), CurveView{});
}

TEST(CurveEditor, SettingACurveTellsNobodyAndFrameAllShowsIt) {
    const Harness h{diagonal(CurveShape::Straight)};
    h.editor->select(1);
    h.editor->setCurve(Curve{{{.x = 10.0, .y = -4.0, .slope = {}}}});
    EXPECT_EQ(h.editor->selected(), std::nullopt) << "there is no second key";
    EXPECT_EQ(h.changes + h.commits, 0);
    h.editor->frameAll();
    const Point at = h.editor->toWindow(10.0, -4.0);
    EXPECT_NEAR(at.x, 100.0F, 0.01F);
    EXPECT_NEAR(at.y, 50.0F, 0.01F);
}

} // namespace
