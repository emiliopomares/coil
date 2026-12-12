// The viewport demo's GL grid (ADR-0020 slice 6) drawn into a real surface, and gl::linkProgram.
#include "gl_harness.hpp"
#include "grid_renderer.hpp"
#include "orbit_camera.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform_sdl3/sdl_gl_context.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/render_backend_contract.hpp>
#include <coil/render/surface.hpp>
#include <coil/render_opengl/gl_api.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <string>

namespace {

using coil::foundation::ErrorCode;
using coil::foundation::Image;
using coil::foundation::Pixel;
using coil::foundation::Size;
using coil::render::SurfaceSize;
using viewport_demo::OrbitCamera;
using viewport_demo::Vec3;

constexpr std::uint32_t kWidth = 64;
constexpr std::uint32_t kHeight = 48;
constexpr Size kView{.width = static_cast<float>(kWidth), .height = static_cast<float>(kHeight)};

/// The grid seen by `camera` in a kWidth x kHeight surface, shown 1:1 and captured.
Image gridSeenBy(const OrbitCamera& camera) {
    auto harness = gpu_tests::GlHarness::create();
    EXPECT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
    if (!harness) {
        return Image{};
    }
    auto& gl = (*harness)->renderer();
    const auto surface = gl.createSurface(SurfaceSize{.width = kWidth, .height = kHeight});
    EXPECT_TRUE(surface.has_value());
    const auto handles = surface ? gl.glSurface(*surface) : std::unexpected{surface.error()};
    auto grid =
        viewport_demo::GridRenderer::create(&coil::platform_sdl3::SdlGlContext::procAddress);
    EXPECT_TRUE(grid.has_value()) << std::format("{}", grid.error());
    if (!handles || !grid) {
        return Image{};
    }
    const auto drawn = (*grid)->draw(*handles, camera, kView);
    EXPECT_TRUE(drawn.has_value()) << std::format("{}", drawn.error());

    coil::render::DrawList frame;
    frame.append(
        coil::render::DrawSurface{.rect = {.origin = {}, .size = kView}, .surface = *surface});
    const auto target = gl.createTarget({.size = kView, .scale = 1.0F});
    EXPECT_TRUE(target.has_value());
    if (!target) {
        return Image{};
    }
    EXPECT_TRUE(gl.submit(*target, frame).has_value());
    EXPECT_TRUE(gl.present(*target).has_value());
    const auto captured = coil::render::captureNow(gl, *target);
    EXPECT_TRUE(captured.has_value());
    return captured ? captured->image : Image{};
}

/// Whether `pixel` is within `tolerance` of (r, g, b), opaque.
::testing::AssertionResult near(Pixel pixel, int r, int g, int b, int tolerance) {
    const bool close = std::abs(pixel.r - r) <= tolerance && std::abs(pixel.g - g) <= tolerance &&
                       std::abs(pixel.b - b) <= tolerance && pixel.a == 255;
    if (close) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure()
           << std::format("pixel ({}, {}, {}, {}) is not ({}, {}, {}) +-{}", pixel.r, pixel.g,
                          pixel.b, pixel.a, r, g, b, tolerance);
}

TEST(GridRenderer, LookingDownTheAxesCrossAtTheCentre) {
    // Nearly straight down at the origin, yaw 0: screen x is world x, so the centre row runs along
    // the X axis (red) and the centre column along the Z axis (blue, drawn over red).
    const OrbitCamera camera{Vec3{}, 0.0F, viewport_demo::kPitchLimit, 10.0F};
    const Image image = gridSeenBy(camera);
    ASSERT_EQ(image.width(), kWidth);
    const Pixel centre = image.pixel(kWidth / 2, kHeight / 2).value_or(Pixel{});
    EXPECT_GT(centre.b, centre.r + 40) << "Z axis (blue) at the centre";
    const Pixel onXAxis = image.pixel(4, kHeight / 2).value_or(Pixel{});
    EXPECT_GT(onXAxis.r, onXAxis.b + 40) << "X axis (red) left of the centre";
}

TEST(GridRenderer, AboveTheHorizonIsSky) {
    // 0.2 rad down with a 25-degree half field of view: the top edge looks 13.5 degrees up, where
    // the sky is mix(0.20,0.21,0.24 -> 0.11,0.12,0.15, 2 sin 13.5deg) = (0.158, 0.168, 0.198).
    const OrbitCamera camera{Vec3{}, 0.0F, 0.2F, 10.0F};
    const Image image = gridSeenBy(camera);
    ASSERT_EQ(image.width(), kWidth);
    EXPECT_TRUE(near(image.pixel(kWidth / 2, 0).value_or(Pixel{}), 40, 43, 50, 3));
}

TEST(GlApi, LinkProgramReportsAShaderThatDoesNotCompile) {
    auto harness = gpu_tests::GlHarness::create();
    ASSERT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
    const auto functions =
        coil::render_opengl::gl::loadGlFunctions(&coil::platform_sdl3::SdlGlContext::procAddress);
    ASSERT_TRUE(functions.has_value());
    const auto program = coil::render_opengl::gl::linkProgram(
        *functions, "#version 410 core\nvoid main() { gl_Position = vec4(0.0); }\n",
        "#version 410 core\nthis is not GLSL\n");
    ASSERT_FALSE(program.has_value());
    EXPECT_EQ(program.error().code(), ErrorCode::Internal);
    EXPECT_NE(program.error().message().find("does not compile"), std::string::npos);
}

} // namespace
