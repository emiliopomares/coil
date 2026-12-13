// SPEC-0054: paths, tessellation and mesh resolution.
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/tessellate.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <variant>
#include <vector>

namespace coil::render {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

/// The highest coverage any triangle of `mesh` gives `point` (DIPs) at `scale`; 0 outside every
/// triangle. Barycentric interpolation, as the backends do it.
float coverageAt(const Mesh& mesh, Point point, float scale = 1.0F) {
    const Point p{.x = point.x * scale, .y = point.y * scale};
    float best = 0.0F;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const MeshVertex& va = mesh.vertices.at(mesh.indices.at(i));
        const MeshVertex& vb = mesh.vertices.at(mesh.indices.at(i + 1));
        const MeshVertex& vc = mesh.vertices.at(mesh.indices.at(i + 2));
        const Point a = vertexPixel(mesh, va, scale);
        const Point b = vertexPixel(mesh, vb, scale);
        const Point c = vertexPixel(mesh, vc, scale);
        const float area = ((b.x - a.x) * (c.y - a.y)) - ((b.y - a.y) * (c.x - a.x));
        if (std::abs(area) < 1e-9F) {
            continue;
        }
        const float wa = (((b.x - p.x) * (c.y - p.y)) - ((b.y - p.y) * (c.x - p.x))) / area;
        const float wb = (((c.x - p.x) * (a.y - p.y)) - ((c.y - p.y) * (a.x - p.x))) / area;
        const float wc = 1.0F - wa - wb;
        constexpr float kSlack = -1e-4F;
        if (wa < kSlack || wb < kSlack || wc < kSlack) {
            continue;
        }
        best = std::max(best, (wa * vertexCoverage(mesh, va, scale)) +
                                  (wb * vertexCoverage(mesh, vb, scale)) +
                                  (wc * vertexCoverage(mesh, vc, scale)));
    }
    return best;
}

/// A five-pointed star drawn in one stroke, so its centre is wound twice.
Path star() {
    Path path;
    std::array<Point, 5> points{};
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float angle = (-kPi / 2.0F) + (static_cast<float>(i) * 4.0F * kPi / 5.0F);
        points.at(i) =
            Point{.x = 50.0F + (40.0F * std::cos(angle)), .y = 50.0F + (40.0F * std::sin(angle))};
    }
    return path.addPolygon(points, true);
}

/// A 60 x 60 square with a 20 x 20 hole, the hole wound the same way as the square.
Path squareWithHole() {
    Path path;
    path.addRect(Rect{.origin = {.x = 0, .y = 0}, .size = {.width = 60, .height = 60}});
    path.addRect(Rect{.origin = {.x = 20, .y = 20}, .size = {.width = 20, .height = 20}});
    return path;
}

TEST(Tessellate, AC1_ASelfIntersectingStarFillsItsCentreOnlyUnderNonZero) {
    const Mesh nonZero = tessellateFill(star(), FillRule::NonZero);
    const Mesh evenOdd = tessellateFill(star(), FillRule::EvenOdd);
    const Point centre{.x = 50, .y = 50};
    const Point tip{.x = 50, .y = 14};    // inside the top point
    const Point outside{.x = 5, .y = 95}; // beyond the outline
    EXPECT_FLOAT_EQ(coverageAt(nonZero, centre), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(evenOdd, centre), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(nonZero, tip), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(evenOdd, tip), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(nonZero, outside), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(evenOdd, outside), 0.0F);
}

TEST(Tessellate, AC1_AHoleWoundTheSameWayIsOnlyEmptyUnderEvenOdd) {
    const Mesh nonZero = tessellateFill(squareWithHole(), FillRule::NonZero);
    const Mesh evenOdd = tessellateFill(squareWithHole(), FillRule::EvenOdd);
    EXPECT_FLOAT_EQ(coverageAt(nonZero, {.x = 30, .y = 30}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(evenOdd, {.x = 30, .y = 30}), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(evenOdd, {.x = 10, .y = 30}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(evenOdd, {.x = 50, .y = 50}), 1.0F);
}

TEST(Tessellate, AC1_OverlappingCirclesFillTheirUnionOrTheirDifference) {
    Path path;
    path.addCircle({.x = 30, .y = 30}, 20).addCircle({.x = 50, .y = 30}, 20);
    const Mesh nonZero = tessellateFill(path, FillRule::NonZero);
    const Mesh evenOdd = tessellateFill(path, FillRule::EvenOdd);
    EXPECT_FLOAT_EQ(coverageAt(nonZero, {.x = 40, .y = 30}), 1.0F) << "the overlap";
    EXPECT_FLOAT_EQ(coverageAt(evenOdd, {.x = 40, .y = 30}), 0.0F) << "the overlap";
    EXPECT_FLOAT_EQ(coverageAt(evenOdd, {.x = 15, .y = 30}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(evenOdd, {.x = 65, .y = 30}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(nonZero, {.x = 40, .y = 5}), 0.0F) << "above both";
}

TEST(Tessellate, AC1_AFillsEdgeRampsOverOnePixelOutside) {
    Path path;
    path.addRect(Rect{.origin = {.x = 10, .y = 10}, .size = {.width = 20, .height = 20}});
    const Mesh mesh = tessellateFill(path, FillRule::NonZero);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 29.9F, .y = 20}), 1.0F);
    EXPECT_NEAR(coverageAt(mesh, {.x = 30.5F, .y = 20}), 0.5F, 1e-4F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 31.1F, .y = 20}), 0.0F);
    // At scale 2 the ramp is half as wide in DIPs.
    EXPECT_NEAR(coverageAt(mesh, {.x = 30.25F, .y = 20}, 2.0F), 0.5F, 1e-4F);
    // A convex corner's ramp has no gap.
    EXPECT_GT(coverageAt(mesh, {.x = 30.3F, .y = 30.3F}), 0.0F);
}

TEST(Tessellate, AC1_ACurveStaysWithinTheTolerance) {
    Path path;
    path.addCircle({.x = 0, .y = 0}, 100);
    const Mesh mesh = tessellateFill(path, FillRule::NonZero, 0.05F);
    for (int step = 0; step < 64; ++step) {
        const float angle = static_cast<float>(step) * kPi / 32.0F;
        const Point inside{.x = 99.9F * std::cos(angle), .y = 99.9F * std::sin(angle)};
        EXPECT_FLOAT_EQ(coverageAt(mesh, inside), 1.0F) << "angle " << angle;
    }
}

TEST(Tessellate, AC1_NothingInsideMakesAnEmptyMesh) {
    Path line;
    line.moveTo({.x = 0, .y = 0}).lineTo({.x = 10, .y = 10});
    EXPECT_TRUE(tessellateFill(line, FillRule::NonZero).indices.empty());
    EXPECT_TRUE(tessellateFill(Path{}, FillRule::NonZero).indices.empty());
}

/// A polyline right then down: (10, 50) -> (60, 50) -> (60, 100).
Path elbow() {
    Path path;
    path.moveTo({.x = 10, .y = 50}).lineTo({.x = 60, .y = 50}).lineTo({.x = 60, .y = 100});
    return path;
}

StrokeStyle styled(float width, LineCap cap, LineJoin join) {
    return StrokeStyle{.width = width, .cap = cap, .join = join};
}

TEST(Tessellate, AC2_AStrokeCoversHalfItsWidthOnEachSide) {
    const Mesh mesh = tessellateStroke(elbow(), styled(10, LineCap::Butt, LineJoin::Miter));
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 30, .y = 50}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 30, .y = 54}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 30, .y = 46}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 30, .y = 57}), 0.0F);
    // The edge ramps across the stroke's edge: half covered right on it.
    EXPECT_NEAR(coverageAt(mesh, {.x = 30, .y = 55}), 0.5F, 1e-4F);
}

TEST(Tessellate, AC2_ButtEndsStopAtTheEndAndSquareAndRoundEndsGoPast) {
    const Point past{.x = 7, .y = 50}; // 3 DIPs before the start
    EXPECT_FLOAT_EQ(
        coverageAt(tessellateStroke(elbow(), styled(10, LineCap::Butt, LineJoin::Miter)), past),
        0.0F);
    EXPECT_FLOAT_EQ(
        coverageAt(tessellateStroke(elbow(), styled(10, LineCap::Square, LineJoin::Miter)), past),
        1.0F);
    EXPECT_FLOAT_EQ(
        coverageAt(tessellateStroke(elbow(), styled(10, LineCap::Round, LineJoin::Miter)), past),
        1.0F);
    // A round end leaves the corner of the square out.
    const Point corner{.x = 6, .y = 46};
    EXPECT_FLOAT_EQ(
        coverageAt(tessellateStroke(elbow(), styled(10, LineCap::Square, LineJoin::Miter)), corner),
        1.0F);
    EXPECT_FLOAT_EQ(
        coverageAt(tessellateStroke(elbow(), styled(10, LineCap::Round, LineJoin::Miter)), corner),
        0.0F);
}

TEST(Tessellate, AC2_JoinsFillTheOutsideCornerTheirWay) {
    const Point miterTip{.x = 64, .y = 46};       // the sharp outside corner
    const Point bevelCut{.x = 63.5F, .y = 46.5F}; // past the bevel's diagonal
    const Point roundGap{.x = 64.2F, .y = 45.8F};
    const Mesh miter = tessellateStroke(elbow(), styled(10, LineCap::Butt, LineJoin::Miter));
    const Mesh bevel = tessellateStroke(elbow(), styled(10, LineCap::Butt, LineJoin::Bevel));
    const Mesh round = tessellateStroke(elbow(), styled(10, LineCap::Butt, LineJoin::Round));
    EXPECT_FLOAT_EQ(coverageAt(miter, miterTip), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(bevel, bevelCut), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(round, roundGap), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(round, {.x = 62, .y = 48}), 1.0F) << "inside the round corner";
}

TEST(Tessellate, AC2_AMiterOverTheLimitIsCutToABevel) {
    // A hairpin: the miter of a 20-degree turn is about 5.8 half-widths long.
    Path path;
    path.moveTo({.x = 0, .y = 0}).lineTo({.x = 100, .y = 0}).lineTo({.x = 0, .y = 35});
    StrokeStyle style = styled(10, LineCap::Butt, LineJoin::Miter);
    const Point farTip{.x = 120, .y = -3};
    style.miterLimit = 10.0F;
    EXPECT_FLOAT_EQ(coverageAt(tessellateStroke(path, style), farTip), 1.0F);
    style.miterLimit = 4.0F;
    EXPECT_FLOAT_EQ(coverageAt(tessellateStroke(path, style), farTip), 0.0F);
}

TEST(Tessellate, AC2_ADotDrawsOnlyWithRoundOrSquareCaps) {
    Path path;
    path.moveTo({.x = 20, .y = 20}).lineTo({.x = 20, .y = 20});
    EXPECT_FLOAT_EQ(coverageAt(tessellateStroke(path, styled(8, LineCap::Round, LineJoin::Miter)),
                               {.x = 22, .y = 22}),
                    1.0F);
    EXPECT_FLOAT_EQ(coverageAt(tessellateStroke(path, styled(8, LineCap::Square, LineJoin::Miter)),
                               {.x = 23, .y = 23}),
                    1.0F);
    EXPECT_TRUE(tessellateStroke(path, styled(8, LineCap::Butt, LineJoin::Miter)).indices.empty());
}

TEST(Tessellate, AC2_ANonPositiveWidthDrawsNothing) {
    EXPECT_TRUE(
        tessellateStroke(elbow(), styled(0, LineCap::Round, LineJoin::Round)).indices.empty());
    EXPECT_TRUE(
        tessellateStroke(elbow(), styled(-1, LineCap::Round, LineJoin::Round)).indices.empty());
}

TEST(Tessellate, AC3_DashesAlternateAtThePatternsLengths) {
    Path path;
    path.moveTo({.x = 0, .y = 0}).lineTo({.x = 100, .y = 0});
    StrokeStyle style = styled(4, LineCap::Butt, LineJoin::Miter);
    style.dashes = {10, 5};
    const Mesh mesh = tessellateStroke(path, style);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 5, .y = 0}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 12.5F, .y = 0}), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 20, .y = 0}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 27.5F, .y = 0}), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 95, .y = 0}), 1.0F);
}

TEST(Tessellate, AC3_TheOffsetShiftsThePatternAndAnOddPatternRepeats) {
    Path path;
    path.moveTo({.x = 0, .y = 0}).lineTo({.x = 100, .y = 0});
    StrokeStyle style = styled(4, LineCap::Butt, LineJoin::Miter);
    style.dashes = {10, 5};
    style.dashOffset = 12.0F; // starts 2 into the gap
    const Mesh shifted = tessellateStroke(path, style);
    EXPECT_FLOAT_EQ(coverageAt(shifted, {.x = 1, .y = 0}), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(shifted, {.x = 5, .y = 0}), 1.0F);
    style.dashes = {10};
    style.dashOffset = 0.0F;
    const Mesh odd = tessellateStroke(path, style); // 10 on, 10 off
    EXPECT_FLOAT_EQ(coverageAt(odd, {.x = 15, .y = 0}), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(odd, {.x = 25, .y = 0}), 1.0F);
}

TEST(Tessellate, AC3_AnOddPatternRepeatedOnceAlternatesAcrossOffsetsPastOnePattern) {
    Path path;
    path.moveTo({.x = 0, .y = 0}).lineTo({.x = 100, .y = 0});
    StrokeStyle style = styled(4, LineCap::Butt, LineJoin::Miter);
    style.dashes = {10, 5, 2}; // as 10 on, 5 off, 2 on, 10 off, 5 on, 2 off
    style.dashOffset = 17.0F;  // the second copy: 10 off first
    const Mesh mesh = tessellateStroke(path, style);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 5, .y = 0}), 0.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 12.5F, .y = 0}), 1.0F);
}

TEST(Tessellate, AC3_APatternSummingToZeroDrawsSolid) {
    Path path;
    path.moveTo({.x = 0, .y = 0}).lineTo({.x = 100, .y = 0});
    StrokeStyle style = styled(4, LineCap::Butt, LineJoin::Miter);
    style.dashes = {0, 0};
    EXPECT_FLOAT_EQ(coverageAt(tessellateStroke(path, style), {.x = 50, .y = 0}), 1.0F);
}

TEST(Mesh, AC4_VerticesResolveAtTheScaleWithAOnePixelFringe) {
    const Mesh stroke{.vertices = {}, .indices = {}, .halfWidth = 2.0F};
    const MeshVertex v{.position = {.x = 10, .y = 20},
                       .coreOffset = {.x = 0, .y = 1},
                       .fringeOffset = {.x = 0, .y = 1},
                       .coverage = 0.0F};
    // Core half-width: 2 x 1 - 0.5 = 1.5 pixels at scale 1; 2 x 2 - 0.5 = 3.5 at scale 2.
    EXPECT_EQ(vertexPixel(stroke, v, 1.0F), (Point{.x = 10, .y = 22.5F}));
    EXPECT_EQ(vertexPixel(stroke, v, 2.0F), (Point{.x = 20, .y = 44.5F}));
    const Mesh fill{.vertices = {}, .indices = {}, .halfWidth = 0.0F};
    EXPECT_EQ(vertexPixel(fill, v, 2.0F), (Point{.x = 20, .y = 41}));
}

TEST(Mesh, AC4_AHairlineFadesByItsWidthAndKeepsAZeroCore) {
    const Mesh hairline{.vertices = {}, .indices = {}, .halfWidth = 0.25F};
    const MeshVertex core{.position = {.x = 0, .y = 0},
                          .coreOffset = {.x = 0, .y = 1},
                          .fringeOffset = {},
                          .coverage = 1.0F};
    EXPECT_FLOAT_EQ(vertexCoverage(hairline, core, 1.0F), 0.5F);
    EXPECT_FLOAT_EQ(vertexCoverage(hairline, core, 2.0F), 1.0F);
    EXPECT_EQ(vertexPixel(hairline, core, 1.0F), (Point{.x = 0, .y = 0}));
}

TEST(Mesh, AC4_AStrokesTotalCoverageAcrossItEqualsItsWidth) {
    Path path;
    path.moveTo({.x = 0, .y = 0}).lineTo({.x = 100, .y = 0});
    for (const float width : {0.5F, 1.0F, 3.0F}) {
        const Mesh mesh = tessellateStroke(path, styled(width, LineCap::Butt, LineJoin::Miter));
        float total = 0.0F;
        constexpr float kStep = 0.01F;
        for (int step = -400; step <= 400; ++step) {
            total += coverageAt(mesh, {.x = 50, .y = static_cast<float>(step) * kStep}) * kStep;
        }
        EXPECT_NEAR(total, width, 0.02F) << "width " << width;
    }
}

TEST(Path, ArcsAndHelpersEndWhereTheyShould) {
    Path path;
    path.arc({.x = 0, .y = 0}, 10, 0, kPi / 2.0F);
    ASSERT_FALSE(path.points().empty());
    EXPECT_NEAR(path.points().back().x, 0.0F, 1e-4F);
    EXPECT_NEAR(path.points().back().y, 10.0F, 1e-4F) << "clockwise on a y-down screen";
    Path ignored;
    ignored.arc({.x = 0, .y = 0}, -1, 0, 1);
    EXPECT_TRUE(ignored.empty());
    Path open;
    open.lineTo({.x = 5, .y = 5});
    ASSERT_EQ(open.verbs().size(), 2U);
    EXPECT_EQ(open.verbs().front(), PathVerb::Move);
    EXPECT_EQ(open.points().front(), (Point{.x = 0, .y = 0}));
}

TEST(Path, ARoundedRectFillsItsBodyButNotItsCorners) {
    Path path;
    path.addRoundedRect(Rect{.origin = {.x = 0, .y = 0}, .size = {.width = 40, .height = 40}},
                        CornerRadii::all(10));
    const Mesh mesh = tessellateFill(path, FillRule::NonZero);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 20, .y = 20}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 1, .y = 20}), 1.0F);
    EXPECT_FLOAT_EQ(coverageAt(mesh, {.x = 0.5F, .y = 0.5F}), 0.0F);
}

TEST(Paint, AC6_PaintAtFollowsEachGradientKind) {
    const Color red{.r = 1, .g = 0, .b = 0, .a = 1};
    const Color blue{.r = 0, .g = 0, .b = 1, .a = 1};
    const std::vector<GradientStop> stops{{.offset = 0, .color = red},
                                          {.offset = 1, .color = blue}};
    const Paint linear =
        LinearGradient{.start = {.x = 0, .y = 0}, .end = {.x = 100, .y = 0}, .stops = stops};
    EXPECT_EQ(paintAt(linear, {.x = -5, .y = 7}), red);
    EXPECT_EQ(paintAt(linear, {.x = 50, .y = 7}), (Color{.r = 0.5F, .g = 0, .b = 0.5F, .a = 1}));
    EXPECT_EQ(paintAt(linear, {.x = 200, .y = 0}), blue);
    const Paint radial = RadialGradient{.center = {.x = 0, .y = 0}, .radius = 10, .stops = stops};
    EXPECT_EQ(paintAt(radial, {.x = 0, .y = 5}), (Color{.r = 0.5F, .g = 0, .b = 0.5F, .a = 1}));
    const Paint sweep = SweepGradient{.center = {.x = 0, .y = 0}, .startAngle = 0, .stops = stops};
    // A quarter turn clockwise on screen is straight down.
    const Color quarter = paintAt(sweep, {.x = 0, .y = 10});
    EXPECT_NEAR(quarter.r, 0.75F, 1e-5F);
    EXPECT_NEAR(quarter.b, 0.25F, 1e-5F);
}

TEST(Paint, AC6_StopsInterpolatePremultipliedAndEqualOffsetsMakeAHardEdge) {
    const Color clear{.r = 0, .g = 0, .b = 0, .a = 0};
    const Color white{.r = 1, .g = 1, .b = 1, .a = 1};
    const Color red{.r = 1, .g = 0, .b = 0, .a = 1};
    const Paint fade =
        LinearGradient{.start = {.x = 0, .y = 0},
                       .end = {.x = 10, .y = 0},
                       .stops = {{.offset = 0, .color = clear}, {.offset = 1, .color = white}}};
    EXPECT_EQ(paintAt(fade, {.x = 5, .y = 0}), (Color{.r = 1, .g = 1, .b = 1, .a = 0.5F}))
        << "no darkening towards transparent black";
    const Paint hard = LinearGradient{.start = {.x = 0, .y = 0},
                                      .end = {.x = 10, .y = 0},
                                      .stops = {{.offset = 0, .color = white},
                                                {.offset = 0.5F, .color = white},
                                                {.offset = 0.5F, .color = red},
                                                {.offset = 1, .color = red}}};
    EXPECT_EQ(paintAt(hard, {.x = 4.9F, .y = 0}), white);
    EXPECT_EQ(paintAt(hard, {.x = 5, .y = 0}), red);
    EXPECT_EQ(paintAt(Paint{red}, {.x = 99, .y = 99}), red);
}

/// How many commands `paint` records.
template <typename Paint>
std::size_t recorded(Paint paint) {
    DrawList list;
    {
        Painter painter{list};
        paint(painter);
    }
    return list.commands().size();
}

TEST(Painter, AC8_PathsRecordOneMeshOrNothing) {
    const Color red{.r = 1, .g = 0, .b = 0, .a = 1};
    Path square;
    square.addRect(Rect{.origin = {.x = 0, .y = 0}, .size = {.width = 10, .height = 10}});
    DrawList list;
    {
        Painter painter{list};
        painter.fillPath(square, red);
        painter.strokePath(square, StrokeStyle{.width = 2}, red);
    }
    ASSERT_EQ(list.commands().size(), 2U);
    const auto* fill = std::get_if<FillMesh>(&list.commands().front());
    ASSERT_NE(fill, nullptr);
    EXPECT_EQ(fill->mesh, tessellateFill(square, FillRule::NonZero));
    EXPECT_EQ(fill->paint, Paint{red});
    const auto* stroke = std::get_if<FillMesh>(&list.commands().back());
    ASSERT_NE(stroke, nullptr);
    EXPECT_FLOAT_EQ(stroke->mesh.halfWidth, 1.0F);
}

TEST(Painter, AC8_DegeneratePathsAndStrokesRecordNothing) {
    const Color red{.r = 1, .g = 0, .b = 0, .a = 1};
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Path square;
    square.addRect(Rect{.origin = {.x = 0, .y = 0}, .size = {.width = 10, .height = 10}});
    Path broken;
    broken.moveTo({.x = 0, .y = 0}).lineTo({.x = nan, .y = 5}).lineTo({.x = 5, .y = 5});
    Path line;
    line.moveTo({.x = 0, .y = 0}).lineTo({.x = 10, .y = 0});
    EXPECT_EQ(recorded([&](Painter& p) { p.fillPath(Path{}, red); }), 0U);
    EXPECT_EQ(recorded([&](Painter& p) { p.fillPath(broken, red); }), 0U);
    EXPECT_EQ(recorded([&](Painter& p) { p.fillPath(line, red); }), 0U) << "covers nothing";
    EXPECT_EQ(recorded([&](Painter& p) { p.strokePath(broken, StrokeStyle{}, red); }), 0U);
    EXPECT_EQ(recorded([&](Painter& p) { p.strokePath(square, StrokeStyle{.width = 0}, red); }),
              0U);
    EXPECT_EQ(recorded([&](Painter& p) { p.strokePath(square, StrokeStyle{.width = nan}, red); }),
              0U);
}

TEST(Painter, AC8_MeshesWithBadIndicesOrValuesRecordNothing) {
    const Color red{.r = 1, .g = 0, .b = 0, .a = 1};
    const MeshVertex a{
        .position = {.x = 0, .y = 0}, .coreOffset = {}, .fringeOffset = {}, .coverage = 1};
    const MeshVertex b{
        .position = {.x = 9, .y = 0}, .coreOffset = {}, .fringeOffset = {}, .coverage = 1};
    const MeshVertex c{
        .position = {.x = 0, .y = 9}, .coreOffset = {}, .fringeOffset = {}, .coverage = 1};
    const Mesh good{.vertices = {a, b, c}, .indices = {0, 1, 2}, .halfWidth = 0};
    EXPECT_EQ(recorded([&](Painter& p) { p.fillMesh(good, red); }), 1U);
    Mesh outOfRange = good;
    outOfRange.indices = {0, 1, 3};
    Mesh partial = good;
    partial.indices = {0, 1};
    Mesh notFinite = good;
    notFinite.vertices.at(1).coverage = std::numeric_limits<float>::infinity();
    Mesh negative = good;
    negative.halfWidth = -1;
    for (const Mesh& bad : {outOfRange, partial, notFinite, negative, Mesh{}}) {
        EXPECT_EQ(recorded([&](Painter& p) { p.fillMesh(bad, red); }), 0U);
    }
}

} // namespace
} // namespace coil::render
