// DrawList -> shape instances: the CPU half of render_opengl, checked without a GPU (ADR-0020
// decisions 7, 8). The shader's coverage is checked against render_software in integration/opengl.
#include "../src/glyph_atlas.hpp"
#include "../src/shape_batch.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;
using coil::render::CornerRadii;
using coil::render::DrawCommand;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::FillRoundedRect;
using coil::render::FontId;
using coil::render::GlyphId;
using coil::render::LinearGradient;
using coil::render::PopClip;
using coil::render::PushClip;
using coil::render::ShapedGlyph;
using coil::render::StrokeBorder;
using coil::render::testing::FakeTextEngine;
using coil::render_opengl::detail::buildFrame;
using coil::render_opengl::detail::buildShapes;
using coil::render_opengl::detail::GlyphAtlas;
using coil::render_opengl::detail::GlyphSource;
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
    auto built = buildShapes(list, scale, 100, 50);
    EXPECT_TRUE(built.has_value() && built->has_value()) << "buildShapes failed";
    return built.has_value() && built->has_value() ? std::move(**built)
                                                   : std::vector<ShapeInstance>{};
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

TEST(ShapeBatch, SoftShapesCoverTheirWholeRamp) {
    const auto result = shapes({FillRoundedRect{
        .rect = rect(10.0F, 10.0F, 20.0F, 10.0F), .radii = {}, .paint = kBlue, .softness = 8.0F}});
    ASSERT_EQ(result.size(), 1U);
    EXPECT_EQ(result.front().quad, (Box{5.0F, 5.0F, 35.0F, 25.0F}));
    EXPECT_EQ(result.front().inner, (Box{8.0F, 0.0F, 0.0F, 0.0F}));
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

/// A run of `text` (code points as glyph ids, 5 DIPs apart) at size 10 from `origin`.
DrawGlyphRun textRun(FontId font, const std::string& text, Point origin, Color color) {
    DrawGlyphRun run{.origin = origin, .run = {}, .color = color};
    run.run.font = font;
    run.run.size = 10.0F;
    float x = 0.0F;
    for (const char c : text) {
        run.run.glyphs.push_back(
            ShapedGlyph{.glyph = GlyphId{.value = static_cast<std::uint32_t>(c)},
                        .position = {.x = x, .y = 0.0F},
                        .advance = 5.0F,
                        .cluster = 0});
        x += 5.0F;
    }
    return run;
}

/// The instances for `list` with glyphs from `engine` through `atlas`; empty (and a test failure)
/// if building fails or the atlas is full.
std::vector<ShapeInstance> glyphShapes(const DrawList& list, float scale, FakeTextEngine& engine,
                                       GlyphAtlas& atlas) {
    auto built =
        buildShapes(list, scale, 100, 50, GlyphSource{.rasterizer = &engine, .atlas = &atlas});
    EXPECT_TRUE(built.has_value() && built->has_value()) << "buildShapes failed";
    return built.has_value() && built->has_value() ? std::move(**built)
                                                   : std::vector<ShapeInstance>{};
}

TEST(ShapeBatch, GlyphsHangFromTheirRoundedPenAndPointIntoTheAtlas) {
    FakeTextEngine engine;
    const FontId font = engine.addFont({});
    GlyphAtlas atlas{64};
    DrawList list;
    // Pen at (10.4, 20.6) rounds to (10, 21); the fake bitmap is 5 x 10 with its top 8 above.
    list.append(textRun(font, "a b", {.x = 10.4F, .y = 20.6F}, kHalfRed));
    const auto result = glyphShapes(list, 1.0F, engine, atlas);
    ASSERT_EQ(result.size(), 2U); // the space draws nothing
    EXPECT_EQ(result.at(0).params.at(0), static_cast<float>(ShapeKind::Glyph));
    EXPECT_EQ(result.at(0).box, (Box{10.0F, 13.0F, 15.0F, 23.0F}));
    EXPECT_EQ(result.at(0).inner, (Box{0.0F, 0.0F, 0.0F, 0.0F}));
    EXPECT_EQ(result.at(0).color, (Box{0.5F, 0.0F, 0.0F, 0.5F}));
    EXPECT_EQ(result.at(1).box, (Box{20.0F, 13.0F, 25.0F, 23.0F})); // pen 10.4 + 10 rounds to 20
    EXPECT_EQ(result.at(1).inner, (Box{5.0F, 0.0F, 0.0F, 0.0F}));   // second slot in the shelf
}

TEST(ShapeBatch, GlyphsAtScaleUseThePixelSize) {
    FakeTextEngine engine;
    const FontId font = engine.addFont({});
    GlyphAtlas atlas{64};
    DrawList list;
    list.append(textRun(font, "a", {.x = 1.0F, .y = 10.0F}, kBlue));
    const auto result = glyphShapes(list, 2.0F, engine, atlas);
    ASSERT_EQ(result.size(), 1U);
    // Pixel size 20: a 10 x 20 bitmap, top 16 above the pen at (2, 20).
    EXPECT_EQ(result.front().box, (Box{2.0F, 4.0F, 12.0F, 24.0F}));
}

TEST(ShapeBatch, AFullAtlasAsksForARebuild) {
    FakeTextEngine engine;
    const FontId font = engine.addFont({});
    GlyphAtlas atlas{8}; // room for one 5 x 10 glyph? no: 10 rows do not fit in 8
    DrawList list;
    list.append(textRun(font, "a", {.x = 0.0F, .y = 10.0F}, kBlue));
    const auto built =
        buildShapes(list, 1.0F, 100, 50, GlyphSource{.rasterizer = &engine, .atlas = &atlas});
    ASSERT_TRUE(built.has_value());
    EXPECT_FALSE(built->has_value());
}

TEST(ShapeBatch, GlyphsWithoutASourceAreUnavailable) {
    FakeTextEngine engine;
    const FontId font = engine.addFont({});
    DrawList list;
    list.append(textRun(font, "a", {.x = 0.0F, .y = 10.0F}, kBlue));
    const auto built = buildShapes(list, 1.0F, 100, 50);
    ASSERT_FALSE(built.has_value());
    EXPECT_EQ(built.error().code(), coil::foundation::ErrorCode::Unavailable);
}

/// Instances for `commands` on a 100 x 50 pixel target, with `surfaces`.
coil::foundation::Expected<std::optional<std::vector<ShapeInstance>>>
withSurfaces(const std::vector<DrawCommand>& commands,
             const coil::render_opengl::detail::SurfaceTextures& surfaces) {
    DrawList list;
    for (const DrawCommand& command : commands) {
        list.append(command);
    }
    return buildShapes(list, 2.0F, 100, 50, GlyphSource{}, surfaces);
}

TEST(ShapeBatch, SurfacesCarryTheirTextureAndSize) {
    const coil::render_opengl::detail::SurfaceTextures surfaces{
        {7, {.texture = 42, .size = {.width = 30, .height = 20}}},
        {8, {.texture = 43, .size = {.width = 0, .height = 20}}}};
    const auto built =
        withSurfaces({coil::render::DrawSurface{.rect = rect(1.25F, 2.0F, 10.0F, 5.0F),
                                                .surface = coil::render::SurfaceId{.value = 7}},
                      coil::render::DrawSurface{.rect = rect(0, 0, 10, 10),
                                                .surface = coil::render::SurfaceId{.value = 8}}},
                     surfaces);
    ASSERT_TRUE(built.has_value());
    const std::vector<ShapeInstance> result =
        built.value_or(std::nullopt).value_or(std::vector<ShapeInstance>{});
    ASSERT_EQ(result.size(), 1U); // the empty surface draws nothing
    EXPECT_EQ(result.front().box, (Box{2.5F, 4.0F, 22.5F, 14.0F}));
    EXPECT_EQ(result.front().quad, (Box{2.0F, 4.0F, 23.0F, 14.0F}));
    EXPECT_EQ(result.front().inner, (Box{0.0F, 0.0F, 30.0F, 20.0F}));
    EXPECT_EQ(result.front().params,
              (Box{static_cast<float>(ShapeKind::Surface), 42.0F, 0.0F, 0.0F}));
}

TEST(ShapeBatch, AnUnknownSurfaceIsNotFound) {
    const auto built =
        withSurfaces({coil::render::DrawSurface{.rect = rect(0, 0, 10, 10),
                                                .surface = coil::render::SurfaceId{.value = 9}}},
                     {});
    ASSERT_FALSE(built.has_value());
    EXPECT_EQ(built.error().code(), coil::foundation::ErrorCode::NotFound);
}

// SPEC-0054: meshes and gradients.

TEST(ShapeBatch, AMeshBecomesOneInstanceAndThreeSnappedCornersPerTriangle) {
    using coil::render::Mesh;
    using coil::render::MeshVertex;
    const Mesh mesh{.vertices = {MeshVertex{.position = {.x = 1.0009F, .y = 2},
                                            .coreOffset = {},
                                            .fringeOffset = {},
                                            .coverage = 1},
                                 MeshVertex{.position = {.x = 9, .y = 2},
                                            .coreOffset = {},
                                            .fringeOffset = {.x = 1, .y = 0},
                                            .coverage = 0},
                                 MeshVertex{.position = {.x = 1, .y = 9},
                                            .coreOffset = {},
                                            .fringeOffset = {},
                                            .coverage = 1}},
                    .indices = {0, 1, 2, 2, 1, 0},
                    .halfWidth = 0};
    DrawList list;
    list.append(FillRect{.rect = rect(0, 0, 4, 4), .paint = kBlue});
    list.append(coil::render::FillMesh{.mesh = mesh, .paint = kHalfRed});
    const auto built = buildFrame(list, 2.0F, 100, 50);
    ASSERT_TRUE(built.has_value() && built->has_value());
    const coil::render_opengl::detail::ShapeFrame frame =
        built.value_or(std::nullopt).value_or(coil::render_opengl::detail::ShapeFrame{});
    ASSERT_EQ(frame.instances.size(), 2U);
    EXPECT_EQ(frame.instances.at(1).params, (Box{static_cast<float>(ShapeKind::Mesh), 0, 6, 0}));
    ASSERT_EQ(frame.corners.size(), 6U);
    // 1.0009 x 2 = 2.0018 pixels, 512.46 / 256, snapped to 512 / 256 = 2.
    EXPECT_EQ(frame.corners.at(0).point, (Box{2.0F, 4.0F, 1.0F, 0.0F}));
    EXPECT_EQ(frame.corners.at(1).point, (Box{19.0F, 4.0F, 0.0F, 0.0F})) << "fringe in pixels";
    EXPECT_EQ(frame.corners.at(0).color, (Box{0.5F, 0.0F, 0.0F, 0.5F}));
    EXPECT_EQ(frame.corners.at(5).point, frame.corners.at(0).point);
}

TEST(ShapeBatch, GradientsGetARowEachAndMeshesOffTargetAreCulled) {
    using coil::render::GradientStop;
    const std::vector<GradientStop> stops{GradientStop{.offset = 0, .color = kBlue},
                                          GradientStop{.offset = 1, .color = kHalfRed}};
    coil::render::Path far;
    far.addRect(rect(500, 500, 10, 10));
    coil::render::Path near;
    near.addRect(rect(10, 10, 10, 10));
    DrawList list;
    {
        coil::render::Painter painter{list};
        painter.fillPath(far, kBlue);
        painter.fillRect(rect(0, 0, 10, 10), coil::render::LinearGradient{.start = {.x = 0, .y = 0},
                                                                          .end = {.x = 10, .y = 0},
                                                                          .stops = stops});
        painter.fillPath(near, coil::render::RadialGradient{
                                   .center = {.x = 15, .y = 15}, .radius = 5, .stops = stops});
    }
    const auto built = buildFrame(list, 1.0F, 100, 50);
    ASSERT_TRUE(built.has_value() && built->has_value());
    const coil::render_opengl::detail::ShapeFrame frame =
        built.value_or(std::nullopt).value_or(coil::render_opengl::detail::ShapeFrame{});
    ASSERT_EQ(frame.instances.size(), 2U) << "the far mesh is culled";
    EXPECT_FLOAT_EQ(frame.instances.at(0).params.at(2), 1.0F) << "the rect's gradient: row 0 + 1";
    EXPECT_EQ(frame.paintRows, 2U);
    EXPECT_EQ(frame.paintWidth, 6U) << "two header texels and two per stop";
    ASSERT_EQ(frame.paints.size(), 12U);
    EXPECT_EQ(frame.paints.at(0), (Box{0, 0, 0, 10})) << "linear: start x, y; end x";
    EXPECT_EQ(frame.paints.at(1), (Box{0, 2, 0, 0})) << "end y, two stops";
    EXPECT_EQ(frame.paints.at(5), (Box{1, 0, 0, 0.5F})) << "the last stop's straight colour";
    EXPECT_EQ(frame.paints.at(6), (Box{1, 15, 15, 5})) << "radial: centre, radius";
    EXPECT_FLOAT_EQ(frame.corners.front().point.at(3), 2.0F) << "the mesh's gradient: row 1 + 1";
}

} // namespace
