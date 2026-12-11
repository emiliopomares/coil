// render_opengl draws what render_software draws: every pixel within 1 per channel (ADR-0020
// decision 7). The scenes stress the coverage rules: fractional edges, rounded corners, borders,
// translucent overlap, nested fractional clips, and display scales.
#include "gl_harness.hpp"

#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/render_backend_contract.hpp>
#include <coil/render_software/software_render_backend.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <format>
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

} // namespace
