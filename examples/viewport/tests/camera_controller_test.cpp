// The viewport demo's camera controller: which drags orbit or pan, capture, and zoom to pointer.
#include "camera_controller.hpp"
#include "orbit_camera.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>

#include <gtest/gtest.h>

#include <array>
#include <optional>

namespace {

using coil::core::CaptureRequest;
using coil::core::Intent;
using coil::core::Reply;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::platform::KeyModifiers;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using viewport_demo::CameraController;
using viewport_demo::DragMode;
using viewport_demo::OrbitCamera;
using viewport_demo::Vec3;

constexpr PointerId kMouse{.value = 1};
constexpr PointerId kOtherPointer{.value = 2};
/// The viewport's content, offset in the window so that root and view positions differ.
constexpr Rect kView{.origin = {.x = 200.0F, .y = 10.0F},
                     .size = {.width = 800.0F, .height = 600.0F}};
constexpr Point kInside{.x = 500.0F, .y = 300.0F};

OrbitCamera home() {
    return OrbitCamera{Vec3{}, 0.5F, 0.6F, 12.0F};
}

CameraController::Outcome send(CameraController& controller, const Intent& intent) {
    return controller.handle(coil::core::RoutedIntent{intent, coil::core::WidgetHandle{}}, kView);
}

CameraController::Outcome press(CameraController& controller, PointerButton button,
                                KeyModifiers modifiers = {}, PointerId pointer = kMouse) {
    return send(controller, coil::core::PointerDown{.pointer = pointer,
                                                    .button = button,
                                                    .position = kInside,
                                                    .modifiers = modifiers});
}

CameraController::Outcome moveTo(CameraController& controller, Point position,
                                 PointerId pointer = kMouse) {
    return send(controller, coil::core::PointerMove{.pointer = pointer, .position = position});
}

CameraController::Outcome release(CameraController& controller, PointerButton button,
                                  PointerId pointer = kMouse) {
    return send(controller,
                coil::core::PointerUp{.pointer = pointer, .button = button, .position = kInside});
}

TEST(CameraController, PrimaryDragOrbitsWithCapture) {
    CameraController controller{home()};
    const CameraController::Outcome down = press(controller, PointerButton::Primary);
    EXPECT_EQ(down.reply, Reply::handled().capturePointer());
    EXPECT_FALSE(down.moved);
    EXPECT_EQ(controller.dragging(), std::optional{DragMode::Orbit});

    const CameraController::Outcome moved =
        moveTo(controller, Point{.x = kInside.x + 50.0F, .y = kInside.y + 20.0F});
    EXPECT_EQ(moved.reply, Reply::handled());
    EXPECT_TRUE(moved.moved);
    OrbitCamera expected = home();
    expected.orbit(50.0F, 20.0F);
    EXPECT_FLOAT_EQ(controller.camera().yaw(), expected.yaw());
    EXPECT_FLOAT_EQ(controller.camera().pitch(), expected.pitch());
    EXPECT_EQ(controller.camera().target(), Vec3{});

    const CameraController::Outcome up = release(controller, PointerButton::Primary);
    EXPECT_EQ(up.reply.captureRequest(), CaptureRequest::Release);
    EXPECT_EQ(controller.dragging(), std::nullopt);
}

TEST(CameraController, MovesAreRelativeToTheLastPosition) {
    CameraController controller{home()};
    static_cast<void>(press(controller, PointerButton::Primary));
    static_cast<void>(moveTo(controller, Point{.x = kInside.x + 10.0F, .y = kInside.y}));
    static_cast<void>(moveTo(controller, Point{.x = kInside.x + 30.0F, .y = kInside.y}));
    OrbitCamera expected = home();
    expected.orbit(30.0F, 0.0F);
    EXPECT_FLOAT_EQ(controller.camera().yaw(), expected.yaw());
}

/// A press that starts a pan.
struct PanStart {
    PointerButton button = PointerButton::Primary;
    KeyModifiers modifiers;
};

/// A drag started by `start` pans like OrbitCamera::pan and leaves the orbit alone.
void expectPans(PanStart start) {
    const Point to{.x = kInside.x - 40.0F, .y = kInside.y + 15.0F};
    OrbitCamera expected = home();
    expected.pan(-40.0F, 15.0F, kView.size);
    CameraController controller{home()};
    EXPECT_EQ(press(controller, start.button, start.modifiers).reply,
              Reply::handled().capturePointer());
    EXPECT_EQ(controller.dragging(), std::optional{DragMode::Pan});
    EXPECT_TRUE(moveTo(controller, to).moved);
    EXPECT_EQ(controller.camera().target(), expected.target());
    EXPECT_FLOAT_EQ(controller.camera().yaw(), home().yaw());
}

TEST(CameraController, ShiftPrimarySecondaryAndMiddleDragsPan) {
    const std::array cases{PanStart{.button = PointerButton::Primary, .modifiers = {.shift = true}},
                           PanStart{.button = PointerButton::Secondary},
                           PanStart{.button = PointerButton::Middle}};
    for (const PanStart& start : cases) {
        SCOPED_TRACE(static_cast<int>(start.button));
        expectPans(start);
    }
}

TEST(CameraController, ScrollZoomsTowardsThePointerInViewCoordinates) {
    CameraController controller{home()};
    const CameraController::Outcome zoomed =
        send(controller, coil::core::Scroll{.position = kInside, .deltaY = 1.5F});
    EXPECT_EQ(zoomed.reply, Reply::handled());
    EXPECT_TRUE(zoomed.moved);
    OrbitCamera expected = home();
    expected.zoomAt(1.5F, Point{.x = kInside.x - kView.left(), .y = kInside.y - kView.top()},
                    kView.size);
    EXPECT_FLOAT_EQ(controller.camera().distance(), expected.distance());
    EXPECT_EQ(controller.camera().target(), expected.target());
    EXPECT_NE(controller.camera().target(), Vec3{}); // Off-centre pointer: the target moved.
}

TEST(CameraController, ZoomGoesStraightTowardsTheMiddleOfTheView) {
    CameraController controller{home()};
    controller.zoom(1.0F, kView.size);
    EXPECT_FLOAT_EQ(controller.camera().distance(), 12.0F * viewport_demo::kZoomPerStep);
    EXPECT_NEAR(controller.camera().target().x, 0.0F, 1e-4F) << "the middle is the target";
    EXPECT_NEAR(controller.camera().target().z, 0.0F, 1e-4F);
    controller.zoom(-1.0F, kView.size);
    EXPECT_NEAR(controller.camera().distance(), 12.0F, 1e-4F) << "out undoes in";
}

TEST(CameraController, SidewaysScrollIsNotHandled) {
    CameraController controller{home()};
    const CameraController::Outcome sideways =
        send(controller, coil::core::Scroll{.position = kInside, .deltaX = 2.0F});
    EXPECT_FALSE(sideways.reply.isHandled());
    EXPECT_FALSE(sideways.moved);
}

TEST(CameraController, IgnoresWhatIsNotPartOfADrag) {
    CameraController controller{home()};
    EXPECT_FALSE(moveTo(controller, kInside).reply.isHandled());
    EXPECT_FALSE(release(controller, PointerButton::Primary).reply.isHandled());
    EXPECT_FALSE(press(controller, PointerButton::Back).reply.isHandled());

    static_cast<void>(press(controller, PointerButton::Primary));
    // A second button or pointer neither restarts nor moves the drag.
    EXPECT_FALSE(press(controller, PointerButton::Secondary).reply.isHandled());
    EXPECT_FALSE(moveTo(controller, Point{.x = 0.0F, .y = 0.0F}, kOtherPointer).reply.isHandled());
    EXPECT_FALSE(release(controller, PointerButton::Primary, kOtherPointer).reply.isHandled());
    EXPECT_EQ(controller.dragging(), std::optional{DragMode::Orbit});
    EXPECT_FLOAT_EQ(controller.camera().yaw(), home().yaw());
}

TEST(CameraController, ResetRestoresTheHomeCameraAndEndsTheDrag) {
    CameraController controller{home()};
    static_cast<void>(press(controller, PointerButton::Secondary));
    static_cast<void>(moveTo(controller, Point{.x = 0.0F, .y = 0.0F}));
    controller.reset();
    EXPECT_EQ(controller.camera().target(), home().target());
    EXPECT_FLOAT_EQ(controller.camera().distance(), home().distance());
    EXPECT_EQ(controller.dragging(), std::nullopt);
}

} // namespace
