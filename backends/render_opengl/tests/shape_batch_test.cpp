// DrawList -> shape instances: the CPU half of render_opengl, checked without a GPU (ADR-0020
// decisions 7, 8). The shader's coverage is checked against render_software in integration/opengl.
#include "../src/shape_batch.hpp"

#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>

#include <gtest/gtest.h>

#include <array>
#include <limits>
#include <vector>

namespace {

using coil::foundation::Rect;
using coil::render::Color;
using coil::render::CornerRadii;
using coil::render::DrawCommand;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::FillRoundedRect;
using coil::render::LinearGradient;
using coil::render::PopClip;
using coil::render::PushClip;
using coil::render::StrokeBorder;
using coil::render_opengl::detail::buildShapes;
using coil::render_opengl::detail::ShapeInstance;
using coil::render_opengl::detail::ShapeKind;

constexpr Color kHalfRed{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 0.5F};
constexpr Color kBlue{.r = 0.0F, .g = 0.0F, .b = 1.0F, .a = 1.0F};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// Instances for `commands` on a 100 x 50 pixel target at `scale`.
std::vector<ShapeInstance> shapes(const std::vector<DrawCommand>& commands, float scale = 1.0F) {
    DrawList list;
    for (const DrawCommand& command : commands) {
        list.append(command);
    }
    return buildShapes(list, scale, 100, 50);
}

using Box = std::array<float, 4>;

TEST(ShapeBatch, RectsBecomeInstancesOverTheirWholePixels) {
    const auto result =
        shapes({FillRect{.rect = rect(1.5F, 2.25F, 10.0F, 5.0F), .paint = kHalfRed}});
    ASSERT_EQ(result.size(), 1U);
    const ShapeInstance& shape = result.front();
    EXPECT_EQ(shape.params.at(0), static_cast<float>(ShapeKind::Rect));
    EXPECT_EQ(shape.box, (Box{1.5F, 2.25F, 11.5F, 7.25F}));
    EXPECT_EQ(shape.quad, (Box{1.0F, 2.0F, 12.0F, 8.0F}));   // rounded out to whole pixels
    EXPECT_EQ(shape.color, (Box{0.5F, 0.0F, 0.0F, 0.5F}));   // premultiplied
    EXPECT_EQ(shape.clip, (Box{0.0F, 0.0F, 100.0F, 50.0F})); // the whole target
}

TEST(ShapeBatch, ScaleMapsDipsToPixels) {
    const auto result =
        shapes({FillRect{.rect = rect(1.0F, 2.0F, 3.0F, 4.0F), .paint = kBlue}}, 2.0F);
    ASSERT_EQ(result.size(), 1U);
    EXPECT_EQ(result.front().box, (Box{2.0F, 4.0F, 8.0F, 12.0F}));
}

TEST(ShapeBatch, RoundedShapesCoverOneMorePixelForTheirRamp) {
    const auto result = shapes({FillRoundedRect{.rect = rect(10.0F, 10.0F, 20.0F, 10.0F),
                                                .radii = CornerRadii::all(4.0F),
                                                .paint = kBlue}});
    ASSERT_EQ(result.size(), 1U);
    EXPECT_EQ(result.front().params.at(0), static_cast<float>(ShapeKind::RoundedRect));
    EXPECT_EQ(result.front().quad, (Box{9.0F, 9.0F, 31.0F, 21.0F}));
    EXPECT_EQ(result.front().radii, (Box{4.0F, 4.0F, 4.0F, 4.0F}));
}

TEST(ShapeBatch, InvalidRadiiBecomeZero) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto result = shapes({FillRoundedRect{
        .rect = rect(0.0F, 0.0F, 10.0F, 10.0F),
        .radii =
            CornerRadii{.topLeft = nan, .topRight = -3.0F, .bottomRight = 2.0F, .bottomLeft = 0.0F},
        .paint = kBlue}});
    ASSERT_EQ(result.size(), 1U);
    EXPECT_EQ(result.front().radii, (Box{0.0F, 0.0F, 2.0F, 0.0F}));
}

TEST(ShapeBatch, BordersCarryTheirInnerBox) {
    const auto result = shapes({StrokeBorder{.rect = rect(0.0F, 0.0F, 20.0F, 10.0F),
                                             .radii = CornerRadii::all(3.0F),
                                             .width = 2.0F,
                                             .paint = kBlue}});
    ASSERT_EQ(result.size(), 1U);
    EXPECT_EQ(result.front().params.at(0), static_cast<float>(ShapeKind::Border));
    EXPECT_EQ(result.front().inner, (Box{2.0F, 2.0F, 18.0F, 8.0F}));
    EXPECT_EQ(result.front().innerRadii, (Box{1.0F, 1.0F, 1.0F, 1.0F}));

    // A border wider than half the box has no inner box: the whole box is covered.
    const auto solid = shapes({StrokeBorder{.rect = rect(0.0F, 0.0F, 20.0F, 10.0F),
                                            .radii = CornerRadii{},
                                            .width = 6.0F,
                                            .paint = kBlue}});
    ASSERT_EQ(solid.size(), 1U);
    EXPECT_EQ(solid.front().inner, (Box{}));
}

TEST(ShapeBatch, ClipsNestRestoreAndTrimTheQuad) {
    const FillRect everything{.rect = rect(0.0F, 0.0F, 100.0F, 50.0F), .paint = kBlue};
    const auto result = shapes({PushClip{.rect = rect(10.0F, 10.0F, 50.0F, 30.0F)},
                                PushClip{.rect = rect(0.0F, 0.0F, 20.5F, 20.0F)}, everything,
                                PopClip{}, everything, PopClip{}, PopClip{}, everything});
    ASSERT_EQ(result.size(), 3U);
    EXPECT_EQ(result.at(0).clip, (Box{10.0F, 10.0F, 20.5F, 20.0F}));
    EXPECT_EQ(result.at(0).quad, (Box{10.0F, 10.0F, 21.0F, 20.0F}));
    EXPECT_EQ(result.at(1).clip, (Box{10.0F, 10.0F, 60.0F, 40.0F}));
    EXPECT_EQ(result.at(2).clip, (Box{0.0F, 0.0F, 100.0F, 50.0F})); // extra PopClip ignored
}

TEST(ShapeBatch, NothingDrawnGetsNoInstance) {
    const float inf = std::numeric_limits<float>::infinity();
    const auto result = shapes({
        FillRect{.rect = rect(0.0F, 0.0F, 0.0F, 10.0F), .paint = kBlue},             // empty
        FillRect{.rect = rect(0.0F, 0.0F, inf, 10.0F), .paint = kBlue},              // not finite
        FillRect{.rect = rect(200.0F, 0.0F, 10.0F, 10.0F), .paint = kBlue},          // off target
        FillRect{.rect = rect(0.0F, 0.0F, 10.0F, 10.0F), .paint = LinearGradient{}}, // gradient
        PushClip{.rect = rect(50.0F, 0.0F, 10.0F, 10.0F)},
        FillRect{.rect = rect(0.0F, 0.0F, 10.0F, 10.0F), .paint = kBlue}, // clipped out
        PopClip{},
        DrawGlyphRun{}, // not a shape
    });
    EXPECT_TRUE(result.empty());
}

TEST(ShapeBatch, InstancesKeepDrawingOrder) {
    const auto result = shapes({FillRect{.rect = rect(0.0F, 0.0F, 5.0F, 5.0F), .paint = kBlue},
                                FillRect{.rect = rect(1.0F, 1.0F, 5.0F, 5.0F), .paint = kHalfRed}});
    ASSERT_EQ(result.size(), 2U);
    EXPECT_EQ(result.at(0).color, (Box{0.0F, 0.0F, 1.0F, 1.0F}));
    EXPECT_EQ(result.at(1).color, (Box{0.5F, 0.0F, 0.0F, 0.5F}));
}

} // namespace
