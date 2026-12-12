// The viewport demo's orbit camera: placement, orbit, pan, zoom to the pointer, and matrices.
#include "orbit_camera.hpp"

#include <coil/foundation/geometry.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <optional>

namespace {

using coil::foundation::Point;
using coil::foundation::Size;
using viewport_demo::kMaxDistance;
using viewport_demo::kMinDistance;
using viewport_demo::kPitchLimit;
using viewport_demo::Mat4;
using viewport_demo::OrbitCamera;
using viewport_demo::Vec3;

constexpr Size kView{.width = 800.0F, .height = 600.0F};
constexpr Point kCentre{.x = 400.0F, .y = 300.0F};
constexpr float kTolerance = 1e-3F;
/// Screen positions agree to a hundredth of a DIP.
constexpr float kScreenTolerance = 0.01F;

/// Looking at the origin from 10 units away, 45 degrees round and 30 degrees up.
OrbitCamera aCamera() {
    return OrbitCamera{Vec3{}, std::numbers::pi_v<float> / 4.0F, std::numbers::pi_v<float> / 6.0F,
                       10.0F};
}

float distanceBetween(Vec3 a, Vec3 b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}

void expectNear(Point actual, Point expected) {
    EXPECT_NEAR(actual.x, expected.x, kScreenTolerance);
    EXPECT_NEAR(actual.y, expected.y, kScreenTolerance);
}

TEST(OrbitCamera, EyeIsDistanceAwayFromTargetAtPitchHeight) {
    const OrbitCamera camera{Vec3{.x = 1.0F, .y = 2.0F, .z = 3.0F}, 0.0F, 0.5F, 4.0F};
    const Vec3 eye = camera.eye();
    EXPECT_NEAR(distanceBetween(eye, camera.target()), 4.0F, kTolerance);
    EXPECT_NEAR(eye.y - 2.0F, 4.0F * std::sin(0.5F), kTolerance);
    EXPECT_NEAR(eye.x, 1.0F, kTolerance); // Yaw 0 looks along -Z, so the eye is on +Z.
    EXPECT_GT(eye.z, 3.0F);
}

TEST(OrbitCamera, ConstructorClampsPitchAndDistance) {
    const OrbitCamera camera{Vec3{}, 0.0F, 3.0F, 1e9F};
    EXPECT_FLOAT_EQ(camera.pitch(), kPitchLimit);
    EXPECT_FLOAT_EQ(camera.distance(), kMaxDistance);
}

TEST(OrbitCamera, TargetIsAtTheCentreOfTheView) {
    const OrbitCamera camera = aCamera();
    expectNear(camera.project(camera.target(), kView).value_or(Point{}), kCentre);
}

TEST(OrbitCamera, OrbitKeepsTheTargetAndDistance) {
    OrbitCamera camera = aCamera();
    camera.orbit(120.0F, -40.0F);
    EXPECT_EQ(camera.target(), Vec3{});
    EXPECT_NEAR(distanceBetween(camera.eye(), Vec3{}), 10.0F, kTolerance);
    EXPECT_LT(camera.yaw(), std::numbers::pi_v<float> / 4.0F);   // Dragging right turns yaw down.
    EXPECT_LT(camera.pitch(), std::numbers::pi_v<float> / 6.0F); // Dragging up lowers the eye.
}

TEST(OrbitCamera, OrbitStopsShortOfStraightDown) {
    OrbitCamera camera = aCamera();
    camera.orbit(0.0F, 10000.0F);
    EXPECT_FLOAT_EQ(camera.pitch(), kPitchLimit);
    camera.orbit(0.0F, -20000.0F);
    EXPECT_FLOAT_EQ(camera.pitch(), -kPitchLimit);
}

TEST(OrbitCamera, PanMovesTheOldTargetWithThePointer) {
    OrbitCamera camera = aCamera();
    const Vec3 grabbed = camera.target();
    camera.pan(30.0F, -20.0F, kView);
    expectNear(camera.project(grabbed, kView).value_or(Point{}),
               Point{.x = kCentre.x + 30.0F, .y = kCentre.y - 20.0F});
    EXPECT_FLOAT_EQ(camera.distance(), 10.0F);
}

TEST(OrbitCamera, PanIgnoresAnEmptyView) {
    OrbitCamera camera = aCamera();
    camera.pan(30.0F, 20.0F, Size{});
    EXPECT_EQ(camera.target(), Vec3{});
}

TEST(OrbitCamera, ZoomKeepsTheGroundPointUnderThePointer) {
    OrbitCamera camera = aCamera();
    const Point pointer{.x = 610.0F, .y = 420.0F};
    const std::optional<Vec3> ground = camera.groundAt(pointer, kView);
    ASSERT_TRUE(ground.has_value());
    EXPECT_NEAR(ground.value_or(Vec3{}).y, 0.0F, kTolerance);
    camera.zoomAt(2.0F, pointer, kView);
    EXPECT_NEAR(camera.distance(), 10.0F * 0.85F * 0.85F, kTolerance);
    expectNear(camera.project(ground.value_or(Vec3{}), kView).value_or(Point{}), pointer);
}

TEST(OrbitCamera, ZoomOutAlsoKeepsThePointUnderThePointer) {
    OrbitCamera camera = aCamera();
    const Point pointer{.x = 150.0F, .y = 500.0F};
    const Vec3 ground = camera.groundAt(pointer, kView).value_or(Vec3{});
    camera.zoomAt(-3.0F, pointer, kView);
    EXPECT_GT(camera.distance(), 10.0F);
    expectNear(camera.project(ground, kView).value_or(Point{}), pointer);
}

TEST(OrbitCamera, ZoomOverTheSkyZoomsTowardsTheTarget) {
    // 0.2 rad (11 degrees) down with a 25-degree half field of view: the top edge shows sky.
    OrbitCamera camera{Vec3{}, 0.0F, 0.2F, 10.0F};
    const Point sky{.x = 400.0F, .y = 0.0F};
    EXPECT_FALSE(camera.groundAt(sky, kView).has_value());
    camera.zoomAt(1.0F, sky, kView);
    EXPECT_EQ(camera.target(), Vec3{});
    EXPECT_NEAR(camera.distance(), 8.5F, kTolerance);
}

TEST(OrbitCamera, ZoomStaysWithinTheDistanceLimits) {
    OrbitCamera camera = aCamera();
    camera.zoomAt(500.0F, kCentre, kView);
    EXPECT_FLOAT_EQ(camera.distance(), kMinDistance);
    camera.zoomAt(-5000.0F, kCentre, kView);
    EXPECT_FLOAT_EQ(camera.distance(), kMaxDistance);
}

TEST(OrbitCamera, InverseViewProjectionIsTheInverse) {
    OrbitCamera camera = aCamera();
    camera.pan(13.0F, 7.0F, kView);
    const Mat4 product =
        viewport_demo::multiply(camera.viewProjection(kView), camera.inverseViewProjection(kView));
    for (std::size_t col = 0; col < 4; ++col) {
        for (std::size_t row = 0; row < 4; ++row) {
            const float value =
                *std::next(product.cbegin(), static_cast<std::ptrdiff_t>((col * 4) + row));
            EXPECT_NEAR(value, row == col ? 1.0F : 0.0F, kTolerance) << row << "," << col;
        }
    }
}

TEST(OrbitCamera, PointsBehindTheCameraDoNotProject) {
    const OrbitCamera camera = aCamera();
    const Vec3 eye = camera.eye();
    const Vec3 behind{.x = eye.x * 2.0F, .y = eye.y * 2.0F, .z = eye.z * 2.0F};
    EXPECT_FALSE(camera.project(behind, kView).has_value());
}

} // namespace
