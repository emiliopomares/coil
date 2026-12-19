// TransformGizmo: handles drawn from a projection, drags turned into world amounts, snapping,
// cancelling, and the handles shown to automation.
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
#include <coil/widgets/transform_gizmo.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Point;
using coil::platform::KeyModifiers;
using coil::platform::PointerButton;
using coil::widgets::GizmoAxis;
using coil::widgets::GizmoEdit;
using coil::widgets::GizmoMode;
using coil::widgets::TransformGizmo;
using coil::widgets::Vector3;

constexpr coil::platform::WindowId kWindow{.value = 1};
constexpr coil::platform::PointerId kMouse{.value = 1};

/// Counts the presses that get past the gizmo.
class View final : public coil::core::Widget {
public:
    explicit View(coil::core::UiContext& context)
        : Widget(context) {}

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override {
        if (std::holds_alternative<coil::core::PointerDown>(event.intent())) {
            ++presses;
            return coil::core::Reply::handled();
        }
        return coil::core::Reply::unhandled();
    }

    int presses = 0;
};

/// A fixed oblique view: X goes 100 DIPs right per unit, Y 100 up, Z 40 left and 40 down, from
/// (200, 150) for the origin.
std::optional<Point> project(Vector3 point) {
    return Point{.x = 200.0F + (100.0F * point.x) - (40.0F * point.z),
                 .y = 150.0F - (100.0F * point.y) + (40.0F * point.z)};
}

/// A 400 x 300 view with the gizmo over it, on the origin, logging what it reports.
struct Harness {
    Harness() {
        gizmo = &view.addChild(std::make_unique<TransformGizmo>(context));
        gizmo->setProjection(&project);
        gizmo->setTarget(Vector3{});
        gizmo->setOnBegin(
            [this](GizmoMode, std::optional<GizmoAxis> axis) { began.push_back(axis); });
        gizmo->setOnChange([this](const GizmoEdit& edit) { edits.push_back(edit); });
        gizmo->setOnEnd([this](bool stands) { ended.push_back(stands); });
        EXPECT_TRUE(coil::layout::layoutRoot(view, {.width = 400.0F, .height = 300.0F}));
    }

    void press(Point at, KeyModifiers modifiers = {}) {
        static_cast<void>(router.route(coil::core::PointerDown{.window = kWindow,
                                                               .pointer = kMouse,
                                                               .button = PointerButton::Primary,
                                                               .position = at,
                                                               .modifiers = modifiers}));
    }

    void move(Point to) {
        static_cast<void>(router.route(
            coil::core::PointerMove{.window = kWindow, .pointer = kMouse, .position = to}));
    }

    void release(Point at) {
        static_cast<void>(router.route(coil::core::PointerUp{.window = kWindow,
                                                             .pointer = kMouse,
                                                             .button = PointerButton::Primary,
                                                             .position = at}));
    }

    /// Drags from `from` by (dx, dy), releasing there.
    void drag(Point from, float dx, float dy, KeyModifiers modifiers = {}) {
        press(from, modifiers);
        const Point to{.x = from.x + dx, .y = from.y + dy};
        move(to);
        release(to);
    }

    [[nodiscard]] Point grab(std::optional<GizmoAxis> axis) const {
        const std::optional<Point> point = gizmo->grabPoint(axis);
        EXPECT_TRUE(point.has_value());
        return point.value_or(Point{});
    }

    coil::core::UiContext context;
    View view{context};
    coil::core::IntentRouter router{context, view.handle()};
    TransformGizmo* gizmo = nullptr;
    std::vector<std::optional<GizmoAxis>> began;
    std::vector<GizmoEdit> edits;
    std::vector<bool> ended;
};

TEST(TransformGizmo, DraggingAnArrowMovesAlongItsAxisInWorldUnits) {
    Harness h;
    EXPECT_EQ(h.grab(GizmoAxis::X), (Point{.x = 248.0F, .y = 150.0F})) << "80 DIPs long, 0.6 out";
    h.drag(h.grab(GizmoAxis::X), 50.0F, 30.0F);
    EXPECT_EQ(h.began, std::vector<std::optional<GizmoAxis>>{GizmoAxis::X});
    ASSERT_EQ(h.edits.size(), 1U);
    EXPECT_FLOAT_EQ(h.edits.back().amount, 0.5F) << "50 DIPs along X at 100 DIPs a unit";
    EXPECT_EQ(h.edits.back().mode, GizmoMode::Move);
    EXPECT_EQ(h.ended, std::vector<bool>{true});
    EXPECT_EQ(h.view.presses, 0);
}

TEST(TransformGizmo, SnappingKeepsAmountsToSteps) {
    Harness h;
    h.drag(h.grab(GizmoAxis::Y), 0.0F, -30.0F, coil::platform::commandModifier());
    ASSERT_FALSE(h.edits.empty());
    EXPECT_FLOAT_EQ(h.edits.back().amount, 0.5F) << "0.3 to the nearest 0.5, with the command key";
    h.edits.clear();
    h.drag(h.grab(GizmoAxis::Y), 0.0F, -30.0F);
    EXPECT_FLOAT_EQ(h.edits.back().amount, 0.3F) << "without it";
    h.gizmo->setSnapping(true);
    h.edits.clear();
    h.drag(h.grab(GizmoAxis::Y), 0.0F, -10.0F);
    EXPECT_FLOAT_EQ(h.edits.back().amount, 0.0F) << "always, once switched on";
}

TEST(TransformGizmo, CancelPutsTheChangeBackAndPressesElsewhereReachTheView) {
    Harness h;
    h.press(h.grab(GizmoAxis::Z));
    h.move({.x = 100.0F, .y = 250.0F});
    static_cast<void>(h.router.route(coil::core::Cancel{.window = kWindow}));
    ASSERT_EQ(h.edits.size(), 2U);
    EXPECT_FLOAT_EQ(h.edits.back().amount, 0.0F);
    EXPECT_EQ(h.ended, std::vector<bool>{false});
    EXPECT_FALSE(h.gizmo->isDragging());
    h.press({.x = 20.0F, .y = 20.0F});
    h.press({.x = 200.0F, .y = 150.0F});
    EXPECT_EQ(h.view.presses, 2) << "away from the handles, and on the target itself";
}

TEST(TransformGizmo, DraggingARingTurnsAboutItsAxis) {
    Harness h;
    h.gizmo->setMode(GizmoMode::Rotate);
    // The Z ring lies in the XY plane: a circle of 80 DIPs around (200, 150). From 45 degrees up
    // and right to 45 degrees up and left is a quarter turn from X towards Y.
    const float side = 80.0F / std::numbers::sqrt2_v<float>;
    h.press({.x = 200.0F + side, .y = 150.0F - side});
    h.move({.x = 200.0F, .y = 70.0F});
    h.move({.x = 200.0F - side, .y = 150.0F - side});
    h.release({.x = 200.0F - side, .y = 150.0F - side});
    EXPECT_EQ(h.began, std::vector<std::optional<GizmoAxis>>{GizmoAxis::Z});
    ASSERT_FALSE(h.edits.empty());
    EXPECT_NEAR(h.edits.back().amount, std::numbers::pi_v<float> / 2.0F, 1e-4F);
}

TEST(TransformGizmo, ScaleHandlesGiveFactorsOnOneAxisOrAll) {
    Harness h;
    h.gizmo->setMode(GizmoMode::Scale);
    h.drag(h.grab(GizmoAxis::X), 40.0F, 0.0F);
    ASSERT_FALSE(h.edits.empty());
    EXPECT_FLOAT_EQ(h.edits.back().amount, 1.5F) << "half the length further: one and a half";
    h.drag(h.grab(std::nullopt), 20.0F, -20.0F);
    EXPECT_EQ(h.edits.back().axis, std::nullopt);
    EXPECT_NEAR(h.edits.back().amount, 1.0F + (40.0F / std::numbers::sqrt2_v<float> / 80.0F),
                1e-5F);
}

TEST(TransformGizmo, ShowsItsHandlesToAutomationAndHidesWithoutATarget) {
    Harness h;
    h.gizmo->setMode(GizmoMode::Scale);
    const coil::core::AutomationNode tool = h.view.automationSnapshot().children.at(0);
    EXPECT_EQ(tool.info.name, "Scale tool");
    std::vector<std::string> names;
    names.reserve(tool.children.size());
    for (const coil::core::AutomationNode& handle : tool.children) {
        names.push_back(handle.info.name);
    }
    EXPECT_EQ(names, (std::vector<std::string>{"Scale X", "Scale Y", "Scale Z", "Scale all"}));
    h.gizmo->setTarget(std::nullopt);
    const coil::core::AutomationNode hidden = h.view.automationSnapshot().children.at(0);
    EXPECT_TRUE(hidden.info.state.hidden);
    EXPECT_TRUE(hidden.children.empty());
    h.press({.x = 248.0F, .y = 150.0F});
    EXPECT_EQ(h.view.presses, 1) << "no handles to take";
}

} // namespace
