// SPEC-0054: render_software draws meshes from paths, and gradients on every shape.
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render_software/software_render_backend.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <ostream>
#include <vector>

namespace coil::foundation {
inline namespace {

std::ostream& operator<<(std::ostream& os, Pixel pixel) {
    return os << "Pixel{" << int{pixel.r} << ", " << int{pixel.g} << ", " << int{pixel.b} << ", "
              << int{pixel.a} << "}";
}

} // namespace
} // namespace coil::foundation

namespace coil::render_software {
namespace {

using render::Color;
using render::DrawList;
using render::FillRule;
using render::GradientStop;
using render::LineCap;
using render::LineJoin;
using render::Paint;
using render::Painter;
using render::Path;
using render::StrokeStyle;

constexpr Color kRed{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
constexpr Color kBlue{.r = 0.0F, .g = 0.0F, .b = 1.0F, .a = 1.0F};
constexpr Pixel kRedPixel{.r = 255, .g = 0, .b = 0, .a = 255};
constexpr Pixel kClear{};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// `frame` drawn on a fresh `width` x `height` DIP target at `scale`: the back buffer.
Image render(float width, float height, const DrawList& frame, float scale = 1.0F) {
    SoftwareRenderBackend backend;
    const Expected<render::RenderTargetId> id = backend.createTarget(
        render::RenderTargetDesc{.size = {.width = width, .height = height}, .scale = scale});
    EXPECT_TRUE(id.has_value());
    if (!id) {
        return Image{};
    }
    EXPECT_TRUE(backend.submit(*id, frame).has_value());
    return backend.backBuffer(*id).value_or(Image{});
}

Pixel at(const Image& image, std::uint32_t x, std::uint32_t y) {
    return image.pixel(x, y).value_or(Pixel{.r = 1, .g = 2, .b = 3, .a = 4});
}

/// The 8-bit pixel a fully covering paint gives over a clear target, as the rasterizer rounds.
Pixel expected(Color color) {
    const auto toByte = [](float value) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
    };
    return Pixel{
        .r = toByte(color.r), .g = toByte(color.g), .b = toByte(color.b), .a = toByte(color.a)};
}

::testing::AssertionResult isNear(Pixel actual, Pixel wanted) {
    const auto close = [](std::uint8_t a, std::uint8_t b) { return std::abs(a - b) <= 1; };
    if (close(actual.r, wanted.r) && close(actual.g, wanted.g) && close(actual.b, wanted.b) &&
        close(actual.a, wanted.a)) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << actual << " is not within 1 of " << wanted;
}

TEST(SoftwareMesh, AC5_AFilledCircleIsSolidInsideClearOutsideAndRampsAtItsEdge) {
    DrawList frame;
    {
        Painter painter{frame};
        Path circle;
        circle.addCircle({.x = 20, .y = 20}, 10);
        painter.fillPath(circle, kRed);
    }
    for (const float scale : {1.0F, 2.0F}) {
        const Image image = render(40, 40, frame, scale);
        const auto px = [scale](float dip) { return static_cast<std::uint32_t>(dip * scale); };
        EXPECT_EQ(at(image, px(20), px(20)), kRedPixel) << "scale " << scale;
        EXPECT_EQ(at(image, px(13), px(20)), kRedPixel) << "scale " << scale;
        EXPECT_EQ(at(image, px(5), px(20)), kClear) << "scale " << scale;
        EXPECT_EQ(at(image, px(20), px(35)), kClear) << "scale " << scale;
        // Along the edge, partly covered pixels: red with an alpha strictly between.
        int partial = 0;
        for (std::uint32_t x = 0; x < image.width(); ++x) {
            const Pixel pixel = at(image, x, px(20));
            partial += (pixel.a > 0 && pixel.a < 255) ? 1 : 0;
        }
        EXPECT_GE(partial, 2) << "scale " << scale;
    }
}

TEST(SoftwareMesh, AC5_AStrokeCoversItsWidthAndAHoleStaysEmpty) {
    DrawList frame;
    {
        Painter painter{frame};
        Path line;
        line.moveTo({.x = 2, .y = 10}).lineTo({.x = 38, .y = 10});
        painter.strokePath(
            line, StrokeStyle{.width = 4, .cap = LineCap::Butt, .join = LineJoin::Miter}, kBlue);
        Path ring;
        ring.addCircle({.x = 20, .y = 30}, 8).addCircle({.x = 20, .y = 30}, 4);
        painter.fillPath(ring, kRed, FillRule::EvenOdd);
    }
    const Image image = render(40, 40, frame);
    EXPECT_EQ(at(image, 20, 9), expected(kBlue));
    EXPECT_EQ(at(image, 20, 10), expected(kBlue));
    EXPECT_EQ(at(image, 20, 5), kClear);
    EXPECT_EQ(at(image, 20, 14), kClear);
    EXPECT_EQ(at(image, 20, 30), kClear) << "the ring's hole";
    EXPECT_EQ(at(image, 14, 30), kRedPixel) << "the ring";
}

TEST(SoftwareMesh, AC5_MeshesAreClipped) {
    DrawList frame;
    {
        Painter painter{frame};
        painter.pushClip(rect(0, 0, 20, 40));
        Path square;
        square.addRect(rect(5, 5, 30, 30));
        painter.fillPath(square, kRed);
        painter.popClip();
    }
    const Image image = render(40, 40, frame);
    EXPECT_EQ(at(image, 10, 10), kRedPixel);
    EXPECT_EQ(at(image, 25, 10), kClear) << "outside the clip";
}

TEST(SoftwareMesh, AC5_TranslucentStrokesBlendSourceOver) {
    DrawList frame;
    {
        Painter painter{frame};
        painter.fillRect(rect(0, 0, 40, 40), kRed);
        Path line;
        line.moveTo({.x = 0, .y = 20}).lineTo({.x = 40, .y = 20});
        painter.strokePath(line, StrokeStyle{.width = 6}, Color{.r = 0, .g = 0, .b = 1, .a = 0.5F});
    }
    const Image image = render(40, 40, frame);
    EXPECT_TRUE(isNear(at(image, 20, 20), Pixel{.r = 128, .g = 0, .b = 128, .a = 255}));
}

/// Every pixel of `area` (whole pixels) shows paintAt at its centre, within 1 per channel.
void expectPaintedLike(const Image& image, const Paint& paint, Rect area, float scale) {
    for (auto y = static_cast<std::uint32_t>(area.top() * scale);
         y < static_cast<std::uint32_t>(area.bottom() * scale); ++y) {
        for (auto x = static_cast<std::uint32_t>(area.left() * scale);
             x < static_cast<std::uint32_t>(area.right() * scale); ++x) {
            const Point centre{.x = (static_cast<float>(x) + 0.5F) / scale,
                               .y = (static_cast<float>(y) + 0.5F) / scale};
            ASSERT_TRUE(isNear(at(image, x, y), expected(render::paintAt(paint, centre))))
                << "pixel (" << x << ", " << y << ") at scale " << scale;
        }
    }
}

std::vector<GradientStop> threeStops() {
    return {GradientStop{.offset = 0.0F, .color = kRed},
            GradientStop{.offset = 0.5F, .color = Color{.r = 0, .g = 1, .b = 0, .a = 0.5F}},
            GradientStop{.offset = 1.0F, .color = kBlue}};
}

TEST(SoftwareGradient, AC6_RectsShowEachGradientAtPixelCentres) {
    const std::vector<Paint> paints{
        render::LinearGradient{
            .start = {.x = 4, .y = 0}, .end = {.x = 36, .y = 10}, .stops = threeStops()},
        render::RadialGradient{.center = {.x = 20, .y = 12}, .radius = 15, .stops = threeStops()},
        render::SweepGradient{
            .center = {.x = 20, .y = 12}, .startAngle = 0.5F, .stops = threeStops()}};
    for (const Paint& paint : paints) {
        for (const float scale : {1.0F, 2.0F}) {
            DrawList frame;
            {
                Painter painter{frame};
                painter.fillRect(rect(0, 0, 40, 24), paint);
            }
            expectPaintedLike(render(40, 24, frame, scale), paint, rect(0, 0, 40, 24), scale);
        }
    }
}

TEST(SoftwareGradient, AC6_MeshesAndRoundedRectsShowGradientsInside) {
    const Paint paint = render::LinearGradient{
        .start = {.x = 0, .y = 0}, .end = {.x = 40, .y = 0}, .stops = threeStops()};
    DrawList frame;
    {
        Painter painter{frame};
        Path square;
        square.addRect(rect(2, 2, 36, 10));
        painter.fillPath(square, paint);
        painter.fillRoundedRect(rect(2, 20, 36, 10), render::CornerRadii::all(3), paint);
    }
    const Image image = render(40, 32, frame);
    expectPaintedLike(image, paint, rect(3, 3, 34, 8), 1.0F);
    expectPaintedLike(image, paint, rect(6, 21, 28, 8), 1.0F);
    EXPECT_EQ(at(image, 20, 16), kClear);
}

/// A square mesh from (x0, y0) to (x1, y1) in DIPs, fully covered, without fringe.
render::Mesh square(float x0, float y0, float x1, float y1) {
    const auto corner = [](float x, float y) {
        return render::MeshVertex{
            .position = {.x = x, .y = y}, .coreOffset = {}, .fringeOffset = {}, .coverage = 1};
    };
    return render::Mesh{
        .vertices = {corner(x0, y0), corner(x1, y0), corner(x1, y1), corner(x0, y1)},
        .indices = {0, 1, 2, 0, 2, 3},
        .halfWidth = 0};
}

TEST(SoftwareMesh, AC5_CentresOnATrianglesLeftOrBottomEdgeAreItsOthersAreNot) {
    // Every edge runs through pixel centres. As GL's top-left rule in its bottom-up window
    // coordinates: the left and bottom rows are drawn, the right and top ones are not, and the
    // diagonal shared by the two triangles is drawn once.
    DrawList frame;
    {
        Painter painter{frame};
        painter.fillMesh(square(0.5F, 0.5F, 4.5F, 4.5F), Color{.r = 1, .g = 0, .b = 0, .a = 0.5F});
    }
    const Image image = render(6, 6, frame);
    EXPECT_EQ(at(image, 0, 4).a, 128) << "bottom-left corner";
    EXPECT_EQ(at(image, 3, 4).a, 128) << "bottom edge";
    EXPECT_EQ(at(image, 0, 1).a, 128) << "left edge";
    EXPECT_EQ(at(image, 2, 2).a, 128) << "on the diagonal: once";
    EXPECT_EQ(at(image, 4, 2), kClear) << "right edge";
    EXPECT_EQ(at(image, 2, 0), kClear) << "top edge";
}

} // namespace
} // namespace coil::render_software
