// render_opengl draws what render_software draws: every pixel within 1 per channel (ADR-0020
// decision 7). The scenes stress the coverage rules: fractional edges, rounded corners, borders,
// translucent overlap, nested fractional clips, and display scales.
#include "gl_harness.hpp"

#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/render_backend_contract.hpp>
#include <coil/render_software/software_render_backend.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

namespace {

using coil::Image;
using coil::Pixel;
using coil::Rect;
using coil::render::captureNow;
using coil::render::Color;
using coil::render::CornerRadii;
using coil::render::DrawCommand;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::FillRoundedRect;
using coil::render::PopClip;
using coil::render::PushClip;
using coil::render::RenderBackend;
using coil::render::StrokeBorder;
using coil::render::targetDesc;

constexpr Color kRed{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
constexpr Color kHalfBlue{.r = 0.0F, .g = 0.0F, .b = 1.0F, .a = 0.5F};
constexpr Color kTeal{.r = 0.1F, .g = 0.7F, .b = 0.6F, .a = 0.8F};
constexpr Color kWhite{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// `commands` rendered and presented on a fresh `width` x `height` target at `scale`.
Image renderOn(RenderBackend& backend, float width, float height, float scale,
               const std::vector<DrawCommand>& commands) {
    DrawList frame;
    for (const DrawCommand& command : commands) {
        frame.append(command);
    }
    const auto id = backend.createTarget(targetDesc(width, height, scale));
    EXPECT_TRUE(id.has_value());
    if (!id) {
        return Image{};
    }
    EXPECT_TRUE(backend.submit(*id, frame).has_value());
    EXPECT_TRUE(backend.present(*id).has_value());
    const auto captured = captureNow(backend, *id);
    EXPECT_TRUE(captured.has_value());
    return captured ? captured->image : Image{};
}

/// Whether every pixel of `gl` is within 1 per channel of `reference`; names the first misses.
::testing::AssertionResult matches(const Image& gl, const Image& reference) {
    if (gl.width() != reference.width() || gl.height() != reference.height()) {
        return ::testing::AssertionFailure()
               << std::format("size {}x{} vs {}x{}", gl.width(), gl.height(), reference.width(),
                              reference.height());
    }
    const auto near = [](std::uint8_t a, std::uint8_t b) { return std::abs(a - b) <= 1; };
    int misses = 0;
    std::string first;
    for (std::uint32_t y = 0; y < gl.height(); ++y) {
        for (std::uint32_t x = 0; x < gl.width(); ++x) {
            const Pixel a = gl.pixel(x, y).value_or(Pixel{});
            const Pixel b = reference.pixel(x, y).value_or(Pixel{});
            if (near(a.r, b.r) && near(a.g, b.g) && near(a.b, b.b) && near(a.a, b.a)) {
                continue;
            }
            if (++misses <= 5) {
                first += std::format(" ({},{}) gl {},{},{},{} sw {},{},{},{};", x, y, a.r, a.g, a.b,
                                     a.a, b.r, b.g, b.b, b.a);
            }
        }
    }
    if (misses == 0) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << misses << " pixels differ:" << first;
}

/// The scene drawn by both renderers must match.
void expectParity(float width, float height, float scale,
                  const std::vector<DrawCommand>& commands) {
    auto harness = gpu_tests::GlHarness::create();
    ASSERT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
    coil::render_software::SoftwareRenderBackend software;
    const Image reference = renderOn(software, width, height, scale, commands);
    const Image gl = renderOn((*harness)->renderer(), width, height, scale, commands);
    EXPECT_TRUE(matches(gl, reference));
}

TEST(OpenGlParity, FractionalRects) {
    expectParity(40.0F, 30.0F, 1.0F,
                 {FillRect{.rect = rect(1.25F, 2.5F, 20.5F, 10.75F), .paint = kRed},
                  FillRect{.rect = rect(0.3F, 0.3F, 0.4F, 0.4F), .paint = kRed},
                  FillRect{.rect = rect(10.6F, 8.1F, 25.0F, 20.0F), .paint = kHalfBlue}});
}

TEST(OpenGlParity, RoundedRectsAndBorders) {
    expectParity(64.0F, 48.0F, 1.0F,
                 {FillRoundedRect{.rect = rect(2.5F, 3.25F, 40.0F, 30.0F),
                                  .radii = CornerRadii::all(8.0F),
                                  .paint = kTeal},
                  FillRoundedRect{.rect = rect(30.0F, 20.0F, 30.0F, 25.0F),
                                  .radii = CornerRadii{.topLeft = 0.0F,
                                                       .topRight = 12.0F,
                                                       .bottomRight = 3.0F,
                                                       .bottomLeft = 30.0F},
                                  .paint = kHalfBlue},
                  StrokeBorder{.rect = rect(5.5F, 5.5F, 50.0F, 35.0F),
                               .radii = CornerRadii::all(6.0F),
                               .width = 2.5F,
                               .paint = kWhite}});
}

TEST(OpenGlParity, SoftShapes) {
    const FillRoundedRect shadow{.rect = rect(12.5F, 10.25F, 36.0F, 22.0F),
                                 .radii = CornerRadii::all(6.0F),
                                 .paint = kTeal,
                                 .softness = 14.0F};
    const FillRect behind{.rect = rect(0.0F, 0.0F, 64.0F, 48.0F), .paint = kWhite};
    expectParity(64.0F, 48.0F, 1.0F, {behind, shadow});
    expectParity(64.0F, 48.0F, 2.0F,
                 {behind, PushClip{.rect = rect(0.0F, 0.0F, 40.5F, 48.0F)}, shadow, PopClip{}});
}

TEST(OpenGlParity, NestedFractionalClips) {
    const FillRect everything{.rect = rect(0.0F, 0.0F, 48.0F, 48.0F), .paint = kTeal};
    expectParity(48.0F, 48.0F, 1.0F,
                 {PushClip{.rect = rect(4.5F, 3.25F, 30.0F, 30.0F)}, everything,
                  PushClip{.rect = rect(10.0F, 10.75F, 30.5F, 9.0F)},
                  FillRoundedRect{.rect = rect(0.0F, 0.0F, 48.0F, 48.0F),
                                  .radii = CornerRadii::all(10.0F),
                                  .paint = kRed},
                  PopClip{}, PopClip{},
                  FillRect{.rect = rect(40.0F, 40.0F, 8.0F, 8.0F), .paint = kRed}});
}

TEST(OpenGlParity, DisplayScale) {
    expectParity(30.0F, 20.0F, 2.0F,
                 {FillRect{.rect = rect(0.0F, 0.0F, 30.0F, 20.0F), .paint = kWhite},
                  FillRoundedRect{.rect = rect(3.0F, 3.0F, 20.0F, 10.0F),
                                  .radii = CornerRadii::all(4.0F),
                                  .paint = kHalfBlue},
                  StrokeBorder{.rect = rect(1.0F, 1.0F, 28.0F, 18.0F),
                               .radii = CornerRadii::all(5.0F),
                               .width = 1.0F,
                               .paint = kRed}});
    expectParity(30.0F, 20.0F, 1.5F,
                 {FillRect{.rect = rect(0.5F, 0.5F, 20.0F, 13.0F), .paint = kTeal}});
}

// SPEC-0054 AC-7: meshes and gradients match too.

/// The commands `paint` records.
std::vector<DrawCommand> painted(const std::function<void(coil::render::Painter&)>& paint) {
    DrawList list;
    {
        coil::render::Painter painter{list};
        paint(painter);
    }
    return {list.commands().begin(), list.commands().end()};
}

void pathScene(coil::render::Painter& painter) {
    using coil::render::LineCap;
    using coil::render::LineJoin;
    using coil::render::Path;
    using coil::render::StrokeStyle;
    painter.fillRect(rect(0.0F, 0.0F, 64.0F, 48.0F), kWhite);
    Path star;
    for (int i = 0; i < 5; ++i) {
        const float angle = (-std::numbers::pi_v<float> / 2.0F) +
                            (static_cast<float>(i) * 4.0F * std::numbers::pi_v<float> / 5.0F);
        const coil::Point point{.x = 20.3F + (16.0F * std::cos(angle)),
                                .y = 21.7F + (16.0F * std::sin(angle))};
        if (i == 0) {
            star.moveTo(point);
        } else {
            star.lineTo(point);
        }
    }
    painter.fillPath(star.close(), kTeal);
    Path wave;
    wave.moveTo({.x = 3.3F, .y = 40.2F})
        .cubicTo({.x = 15.0F, .y = 25.0F}, {.x = 30.0F, .y = 55.0F}, {.x = 60.7F, .y = 33.1F});
    painter.strokePath(wave,
                       StrokeStyle{.width = 3.5F, .cap = LineCap::Round, .join = LineJoin::Round},
                       kHalfBlue);
    Path elbow;
    elbow.moveTo({.x = 40.0F, .y = 5.0F})
        .lineTo({.x = 58.0F, .y = 9.0F})
        .lineTo({.x = 44.5F, .y = 20.0F});
    painter.strokePath(
        elbow, StrokeStyle{.width = 2.0F, .cap = LineCap::Square, .join = LineJoin::Miter}, kRed);
    Path hairline;
    hairline.moveTo({.x = 2.0F, .y = 2.0F}).lineTo({.x = 62.0F, .y = 46.0F});
    StrokeStyle dashed{.width = 0.6F};
    dashed.dashes = {4.0F, 2.0F};
    painter.strokePath(hairline, dashed, kRed);
}

TEST(OpenGlParity, PathsAndStrokes) {
    expectParity(64.0F, 48.0F, 1.0F, painted(pathScene));
    expectParity(64.0F, 48.0F, 2.0F, painted(pathScene));
}

TEST(OpenGlParity, ClippedPaths) {
    expectParity(64.0F, 48.0F, 1.0F, painted([](coil::render::Painter& painter) {
                     painter.pushClip(rect(10.5F, 6.25F, 30.0F, 25.5F));
                     pathScene(painter);
                     painter.popClip();
                 }));
}

void gradientScene(coil::render::Painter& painter) {
    using coil::render::GradientStop;
    const std::vector<GradientStop> stops{GradientStop{.offset = 0.0F, .color = kRed},
                                          GradientStop{.offset = 0.4F, .color = kTeal},
                                          GradientStop{.offset = 0.4F, .color = kHalfBlue},
                                          GradientStop{.offset = 1.0F, .color = kWhite}};
    painter.fillRect(rect(1.0F, 1.0F, 30.0F, 20.0F),
                     coil::render::LinearGradient{.start = {.x = 3.0F, .y = 2.0F},
                                                  .end = {.x = 28.0F, .y = 18.0F},
                                                  .stops = stops});
    painter.fillRoundedRect(rect(33.5F, 1.5F, 29.0F, 20.0F), CornerRadii::all(6.0F),
                            coil::render::RadialGradient{.center = {.x = 48.0F, .y = 11.0F},
                                                         .radius = 14.0F,
                                                         .stops = stops});
    painter.strokeBorder(rect(2.0F, 24.0F, 28.0F, 22.0F), CornerRadii::all(4.0F), 3.0F,
                         coil::render::SweepGradient{.center = {.x = 16.0F, .y = 35.0F},
                                                     .startAngle = 1.0F,
                                                     .stops = stops});
    coil::render::Path disc;
    disc.addCircle({.x = 48.0F, .y = 35.0F}, 11.0F);
    painter.fillPath(disc, coil::render::SweepGradient{.center = {.x = 48.0F, .y = 35.0F},
                                                       .startAngle = 0.0F,
                                                       .stops = stops});
}

TEST(OpenGlParity, Gradients) {
    expectParity(64.0F, 48.0F, 1.0F, painted(gradientScene));
    expectParity(64.0F, 48.0F, 2.0F, painted(gradientScene));
}

TEST(OpenGlParity, MeshEdgesThroughPixelCentres) {
    const auto corner = [](float x, float y) {
        return coil::render::MeshVertex{
            .position = {.x = x, .y = y}, .coreOffset = {}, .fringeOffset = {}, .coverage = 1};
    };
    const coil::render::Mesh mesh{.vertices = {corner(0.5F, 0.5F), corner(4.5F, 0.5F),
                                               corner(4.5F, 4.5F), corner(0.5F, 4.5F)},
                                  .indices = {0, 1, 2, 0, 2, 3},
                                  .halfWidth = 0};
    expectParity(8.0F, 8.0F, 1.0F, painted([&mesh](coil::render::Painter& painter) {
                     painter.fillMesh(mesh, kHalfBlue);
                 }));
}

} // namespace
