// What each node computes, the lit sphere, and recomputing only what changed.
#include "evaluator.hpp"
#include "image_library.hpp"
#include "material_graph.hpp"
#include "texture.hpp"

#include <coil/foundation/image.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

namespace {

using material_editor::Connection;
using material_editor::Evaluator;
using material_editor::ImageLibrary;
using material_editor::MaterialGraph;
using material_editor::NodeId;
using material_editor::NodeKind;
using material_editor::Texel;
using material_editor::Texture;

constexpr std::uint32_t kSide = 32;

/// A graph with its pictures and evaluator.
struct Bench {
    NodeId add(NodeKind kind, std::initializer_list<float> params = {}) {
        const NodeId id = graph.add(kind, {});
        std::size_t index = 0;
        for (const float value : params) {
            EXPECT_TRUE(graph.setParam(id, index++, value));
        }
        return id;
    }

    void wire(NodeId from, NodeId to, std::size_t inlet) {
        EXPECT_EQ(graph.connect(from, to, inlet), Connection::Made);
    }

    std::vector<NodeId> update() { return evaluator.update(graph, library); }

    /// Node `id`'s output at texel (x, y), brought up to date.
    Texel at(NodeId id, std::uint32_t x = 0, std::uint32_t y = 0) {
        update();
        const Texture* const output = evaluator.output(id);
        EXPECT_NE(output, nullptr);
        return output != nullptr ? output->at(x, y) : Texel{};
    }

    /// Node `id`'s preview at pixel (x, y), brought up to date.
    coil::Pixel shown(NodeId id, std::uint32_t x, std::uint32_t y) {
        update();
        const coil::Image* const preview = evaluator.preview(id);
        EXPECT_NE(preview, nullptr);
        return preview != nullptr ? preview->pixel(x, y).value_or(coil::Pixel{}) : coil::Pixel{};
    }

    MaterialGraph graph;
    ImageLibrary library;
    Evaluator evaluator{kSide};
};

void expectNear(Texel actual, Texel expected, const std::string& what, float tolerance = 1e-4F) {
    EXPECT_NEAR(actual.r, expected.r, tolerance) << what;
    EXPECT_NEAR(actual.g, expected.g, tolerance) << what;
    EXPECT_NEAR(actual.b, expected.b, tolerance) << what;
}

/// A 2 x 2 picture: red, green / blue, white.
coil::Image fourColors() {
    coil::Image image{2, 2};
    auto next = image.pixels().begin();
    *next++ = {.r = 255, .g = 0, .b = 0, .a = 255};
    *next++ = {.r = 0, .g = 255, .b = 0, .a = 255};
    *next++ = {.r = 0, .g = 0, .b = 255, .a = 255};
    *next = {.r = 255, .g = 255, .b = 255, .a = 255};
    return image;
}

TEST(NodeOps, ColorMathsWorksOnEachChannel) {
    Bench b;
    const NodeId first = b.add(NodeKind::Color, {0.8F, 0.4F, 0.1F});
    const NodeId second = b.add(NodeKind::Color, {0.5F, 0.5F, 1.0F});
    const NodeId sum = b.add(NodeKind::Add);
    const NodeId product = b.add(NodeKind::Multiply);
    const NodeId blend = b.add(NodeKind::Mix, {0.25F});
    const NodeId invert = b.add(NodeKind::Invert);
    for (const NodeId node : {sum, product, blend}) {
        b.wire(first, node, 0);
        b.wire(second, node, 1);
    }
    b.wire(first, invert, 0);
    expectNear(b.at(sum), {.r = 1.0F, .g = 0.9F, .b = 1.0F}, "a sum stops at 1");
    expectNear(b.at(product), {.r = 0.4F, .g = 0.2F, .b = 0.1F}, "product");
    expectNear(b.at(blend), {.r = 0.725F, .g = 0.425F, .b = 0.325F}, "a quarter of the way");
    expectNear(b.at(invert), {.r = 0.2F, .g = 0.6F, .b = 0.9F}, "invert");
    ASSERT_TRUE(b.graph.setParam(sum, 0, 0.1F));
    ASSERT_TRUE(b.graph.setParam(product, 0, 0.5F));
    expectNear(b.at(sum), {.r = 0.85F, .g = 0.45F, .b = 0.2F}, "a tenth of b added");
    expectNear(b.at(product), {.r = 0.6F, .g = 0.3F, .b = 0.1F}, "half multiplied");
}

TEST(NodeOps, AMaskLimitsWhereMixApplies) {
    Bench b;
    const NodeId blend = b.add(NodeKind::Mix, {1.0F});
    const NodeId mask = b.add(NodeKind::Checker, {2.0F});
    expectNear(b.at(blend), {.r = 1, .g = 1, .b = 1}, "without a mask, b everywhere");
    b.wire(mask, blend, 2);
    expectNear(b.at(blend, 0, 0), {.r = 1, .g = 1, .b = 1}, "white mask: b");
    expectNear(b.at(blend, 31, 0), {}, "black mask: a");
}

TEST(NodeOps, LevelsStretchBetweenBlackAndWhiteAndBendTheMiddle) {
    Bench b;
    const NodeId color = b.add(NodeKind::Color, {0.2F, 0.5F, 0.9F});
    const NodeId levels = b.add(NodeKind::Levels, {0.25F, 0.75F, 1.0F});
    b.wire(color, levels, 0);
    expectNear(b.at(levels), {.r = 0.0F, .g = 0.5F, .b = 1.0F}, "stretched");
    ASSERT_TRUE(b.graph.setParam(levels, 2, 2.0F));
    expectNear(b.at(levels), {.r = 0.0F, .g = std::sqrt(0.5F), .b = 1.0F}, "gamma 2 brightens");
    ASSERT_TRUE(b.graph.setParam(levels, 1, 0.1F));
    expectNear(b.at(levels), {.r = 0.0F, .g = 1.0F, .b = 1.0F}, "white under black: a threshold");
}

TEST(NodeOps, PatternsFillTheSquare) {
    Bench b;
    const NodeId checker = b.add(NodeKind::Checker, {2.0F});
    EXPECT_EQ(b.at(checker, 0, 0).r, 1.0F);
    EXPECT_EQ(b.at(checker, 16, 0).r, 0.0F);
    EXPECT_EQ(b.at(checker, 16, 16).r, 1.0F);
    const NodeId gradient = b.add(NodeKind::Gradient, {0.0F});
    EXPECT_NEAR(b.at(gradient, 0, 5).r, 0.5F / 32.0F, 1e-4F);
    EXPECT_NEAR(b.at(gradient, 31, 5).r, 31.5F / 32.0F, 1e-4F);
    ASSERT_TRUE(b.graph.setParam(gradient, 0, 90.0F));
    EXPECT_NEAR(b.at(gradient, 5, 31).r, 31.5F / 32.0F, 1e-4F) << "top to bottom";
}

TEST(NodeOps, NoiseVariesSmoothlyInRangeAndRepeatsAcrossTheEdge) {
    Bench b;
    const NodeId noise = b.add(NodeKind::Noise, {4.0F, 1.0F});
    const NodeId tile = b.add(NodeKind::TileOffset, {1.0F, 1.0F, 1.0F, 1.0F});
    const NodeId shifted = b.add(NodeKind::Noise, {4.0F, 1.0F});
    b.wire(tile, shifted, 0);
    float lowest = 1.0F;
    float highest = 0.0F;
    float steepest = 0.0F;
    for (std::uint32_t x = 0; x < kSide; ++x) {
        const float value = b.at(noise, x, 9).r;
        lowest = std::min(lowest, value);
        highest = std::max(highest, value);
        steepest = std::max(steepest, std::abs(value - b.at(noise, (x + 1) % kSide, 9).r));
        EXPECT_NEAR(b.at(shifted, x, 9).r, value, 1e-3F) << "one whole tile along is the same";
    }
    EXPECT_GE(lowest, 0.0F);
    EXPECT_LE(highest, 1.0F);
    EXPECT_GT(highest - lowest, 0.2F);
    EXPECT_LT(steepest, 0.3F) << "no seam, also from the last column to the first";
}

TEST(NodeOps, APictureIsReadThroughItsUvs) {
    Bench b;
    const NodeId image = b.add(NodeKind::Image);
    expectNear(b.at(image), {}, "no picture yet: black");
    ASSERT_TRUE(b.graph.setImage(image, b.library.add("four.png", fourColors())));
    const Texel red{.r = 1, .g = 0, .b = 0};
    const Texel green{.r = 0, .g = 1, .b = 0};
    const Texel blue{.r = 0, .g = 0, .b = 1};
    expectNear(b.at(image, 8, 8), red, "upper left", 0.1F);
    expectNear(b.at(image, 24, 8), green, "upper right", 0.1F);
    const NodeId offset = b.add(NodeKind::TileOffset, {1.0F, 1.0F, 0.5F, 0.0F});
    b.wire(offset, image, 0);
    expectNear(b.at(image, 8, 8), green, "shifted half a picture left", 0.1F);
    EXPECT_FALSE(b.graph.disconnect(image, 0) == std::nullopt);
    const NodeId turn = b.add(NodeKind::Rotate, {90.0F});
    b.wire(turn, image, 0);
    expectNear(b.at(image, 24, 8), red, "a quarter turn clockwise", 0.1F);
    expectNear(b.at(image, 8, 8), blue, "the lower left corner comes up", 0.1F);
}

TEST(NodeOps, TilingRepeatsAndWarpFollowsItsMap) {
    Bench b;
    const NodeId tile = b.add(NodeKind::TileOffset, {4.0F, 2.0F, 0.25F, 0.5F});
    const Texel middle = b.at(tile, 16, 16);
    EXPECT_NEAR(middle.r, (16.5F / 32.0F * 4.0F) + 0.25F, 1e-4F);
    EXPECT_NEAR(middle.g, (16.5F / 32.0F * 2.0F) + 0.5F, 1e-4F);
    const NodeId warp = b.add(NodeKind::Warp, {0.2F});
    EXPECT_NEAR(b.at(warp, 16, 16).r, 16.5F / 32.0F, 1e-4F) << "no map: nothing moves";
    const NodeId map = b.add(NodeKind::Color, {1.0F, 0.0F, 0.5F});
    b.wire(map, warp, 1);
    EXPECT_NEAR(b.at(warp, 16, 16).r, (16.5F / 32.0F) + 0.1F, 1e-4F);
    EXPECT_NEAR(b.at(warp, 16, 16).g, (16.5F / 32.0F) - 0.1F, 1e-4F);
}

TEST(NodeOps, AUvPreviewShowsTheFractionsAsRedAndGreen) {
    Bench b;
    const NodeId tile = b.add(NodeKind::TileOffset, {2.0F, 1.0F, 0.0F, 0.0F});
    const coil::Pixel pixel = b.shown(tile, 24, 8); // u = 1.53, v = 0.27
    EXPECT_NEAR(pixel.r, 0.53F * 255.0F, 2.0F);
    EXPECT_NEAR(pixel.g, 0.27F * 255.0F, 2.0F);
    EXPECT_EQ(pixel.b, 0);
}

TEST(Material, ItIsALitBallOnATransparentSquare) {
    Bench b;
    const NodeId material = b.add(NodeKind::Material);
    EXPECT_EQ(b.shown(material, 0, 0).a, 0) << "the corners are empty";
    EXPECT_EQ(b.shown(material, 16, 16).a, 255);
    const int upperLeft = b.shown(material, 10, 8).r;
    const int lowerRight = b.shown(material, 22, 25).r;
    EXPECT_GT(upperLeft, lowerRight + 40) << "the key light is up and to the left";
    EXPECT_EQ(b.evaluator.output(material), nullptr) << "nothing can be wired from it";
}

TEST(Material, ItsInletsDriveTheSurface) {
    Bench b;
    const NodeId material = b.add(NodeKind::Material, {0.6F, 0.0F});
    const NodeId red = b.add(NodeKind::Color, {0.9F, 0.05F, 0.05F});
    b.wire(red, material, 0);
    const coil::Pixel painted = b.shown(material, 12, 12);
    EXPECT_GT(painted.r, painted.g + 60) << "a red base colour";

    ASSERT_TRUE(b.graph.setParam(material, 0, 0.15F));
    const coil::Pixel glossy = b.shown(material, 12, 11);
    ASSERT_TRUE(b.graph.setParam(material, 0, 1.0F));
    const coil::Pixel rough = b.shown(material, 12, 11);
    EXPECT_GT(glossy.g, rough.g + 40) << "a white highlight on a smooth ball";

    const NodeId leaning = b.add(NodeKind::Color, {0.1F, 0.5F, 0.8F}); // Normals lean left.
    const int before = b.shown(material, 20, 16).r;
    b.wire(leaning, material, 3);
    EXPECT_GT(b.shown(material, 20, 16).r, before + 10) << "towards the key light";
}

TEST(Material, MapsScaleRoughnessAndMetallic) {
    Bench b;
    const NodeId material = b.add(NodeKind::Material, {1.0F, 0.0F});
    const NodeId map = b.add(NodeKind::Color, {0.15F, 0.15F, 0.15F});
    const int rough = b.shown(material, 12, 11).g;
    b.wire(map, material, 1);
    EXPECT_GT(b.shown(material, 12, 11).g, rough) << "a dark roughness map makes it glossy";
    const int plastic = b.shown(material, 16, 26).g;
    ASSERT_TRUE(b.graph.setParam(material, 1, 1.0F));
    const int metal = b.shown(material, 16, 26).g;
    EXPECT_LT(metal, plastic - 10) << "metal has no diffuse light of its own";
    b.wire(map, material, 2);
    EXPECT_GT(b.shown(material, 16, 26).g, metal + 8) << "a dark map makes it mostly plastic";
}

TEST(NodeOps, ABigPictureShrinksToItsMeanAndNotToStrayPixels) {
    Bench b;
    coil::Image stripes{256, 256}; // One-pixel black and white columns.
    std::size_t index = 0;
    for (coil::Pixel& pixel : stripes.pixels()) {
        const std::uint8_t level = index++ % 2 == 0 ? 255 : 0;
        pixel = {.r = level, .g = level, .b = level, .a = 255};
    }
    const NodeId image = b.add(NodeKind::Image);
    ASSERT_TRUE(b.graph.setImage(image, b.library.add("stripes.png", stripes)));
    const NodeId shift = b.add(NodeKind::TileOffset, {1.0F, 1.0F, 1.0F / 512.0F, 0.0F});
    b.wire(shift, image, 0); // Sampling lands on one column: without shrinking, all one colour.
    expectNear(b.at(image, 7, 7), {.r = 0.5F, .g = 0.5F, .b = 0.5F}, "grey", 0.01F);
}

TEST(Evaluator, OnlyWhatAChangeReachesIsComputedAgain) {
    Bench b;
    const NodeId first = b.add(NodeKind::Color);
    const NodeId second = b.add(NodeKind::Color);
    const NodeId sum = b.add(NodeKind::Add);
    const NodeId material = b.add(NodeKind::Material);
    b.wire(first, sum, 0);
    b.wire(second, sum, 1);
    b.wire(sum, material, 0);
    EXPECT_EQ(b.update().size(), 4U);
    EXPECT_TRUE(b.update().empty());
    ASSERT_TRUE(b.graph.move(sum, {.x = 50, .y = 60}));
    b.graph.raise(first);
    EXPECT_TRUE(b.update().empty()) << "moving a node changes no picture";
    ASSERT_TRUE(b.graph.setParam(second, 0, 0.1F));
    EXPECT_EQ(b.update(), (std::vector<NodeId>{second, sum, material}));
    b.graph.disconnect(material, 0);
    EXPECT_EQ(b.update(), std::vector<NodeId>{material});
}

TEST(Evaluator, GoingBackToAnEarlierGraphShowsItsPicturesAgain) {
    Bench b;
    const NodeId color = b.add(NodeKind::Color, {1.0F, 0.0F, 0.0F});
    const NodeId invert = b.add(NodeKind::Invert);
    b.wire(color, invert, 0);
    b.update();
    const MaterialGraph earlier = b.graph;
    ASSERT_TRUE(b.graph.setParam(color, 0, 0.0F));
    expectNear(b.at(invert), {.r = 1, .g = 1, .b = 1}, "edited");
    b.graph = earlier;
    expectNear(b.at(invert), {.r = 0, .g = 1, .b = 1}, "undone");
    ASSERT_TRUE(b.graph.remove(color));
    expectNear(b.at(invert), {.r = 1, .g = 1, .b = 1}, "nothing connected: black inverted");
    EXPECT_EQ(b.evaluator.preview(color), nullptr) << "removed nodes are forgotten";
}

} // namespace
