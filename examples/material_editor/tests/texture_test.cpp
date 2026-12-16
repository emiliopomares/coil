// Textures: wrapping bilinear sampling, and pictures halved for shrinking without shimmer.
#include "texture.hpp"

#include <coil/foundation/image.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>

namespace {

using material_editor::Pyramid;
using material_editor::Texel;
using material_editor::Texture;

constexpr Texel kRed{.r = 1.0F, .g = 0.0F, .b = 0.0F};
constexpr Texel kBlue{.r = 0.0F, .g = 0.0F, .b = 1.0F};

/// A 2 x 1 texture: red, then blue.
Texture redBlue() {
    Texture texture{2, 1, kRed};
    texture.texels().back() = kBlue;
    return texture;
}

/// A `side` x `side` picture of one-pixel black and white squares.
coil::Image fineChecker(std::uint32_t side) {
    coil::Image image{side, side};
    std::size_t index = 0;
    for (coil::Pixel& pixel : image.pixels()) {
        const bool white = ((index % side) + (index / side)) % 2 == 0;
        const std::uint8_t level = white ? 255 : 0;
        pixel = {.r = level, .g = level, .b = level, .a = 255};
        ++index;
    }
    return image;
}

TEST(Texture, SamplingIsExactAtTexelCentresBlendsBetweenThemAndRepeats) {
    const Texture texture = redBlue();
    EXPECT_EQ(texture.sample(0.25F, 0.5F), kRed);
    EXPECT_EQ(texture.sample(0.75F, 0.5F), kBlue);
    EXPECT_EQ(texture.sample(0.5F, 0.5F), (Texel{.r = 0.5F, .g = 0.0F, .b = 0.5F}));
    EXPECT_EQ(texture.sample(0.0F, 0.5F), (Texel{.r = 0.5F, .g = 0.0F, .b = 0.5F}))
        << "the left edge blends with the right one";
    EXPECT_EQ(texture.sample(3.25F, -1.5F), kRed);
    EXPECT_EQ(texture.sample(-0.25F, 0.5F), kBlue);
}

TEST(Texture, NothingToSampleIsBlack) {
    const Texture texture = redBlue();
    EXPECT_EQ(Texture{}.sample(0.5F, 0.5F), Texel{});
    EXPECT_EQ(texture.sample(NAN, 0.5F), Texel{});
}

TEST(Texture, AColumnTexelIsFoundByItsRow) {
    Texture texture{2, 3};
    *std::next(texture.texels().begin(), 5) = kBlue;
    EXPECT_EQ(texture.at(1, 2), kBlue);
    EXPECT_EQ(texture.sample(0.75F, 2.5F / 3.0F), kBlue);
}

TEST(Pyramid, ShrinkingAFineCheckerGivesGreyAndNotShimmer) {
    const Pyramid pyramid{fineChecker(64)};
    EXPECT_EQ(pyramid.levels(), 7U) << "64, 32, 16, 8, 4, 2, 1";
    const float close = pyramid.sample(0.5F / 64.0F, 0.5F / 64.0F, 1.0F / 64.0F, 0.0F).r;
    EXPECT_FLOAT_EQ(close, 1.0F) << "one pixel per pixel: the picture itself";
    EXPECT_NEAR(pyramid.sample(0.13F, 0.4F, 1.0F / 8.0F, 0.0F).r, 0.5F, 1e-5F);
    EXPECT_NEAR(pyramid.sample(0.13F, 0.4F, 0.0F, 1.0F / 8.0F).r, 0.5F, 1e-5F);
    EXPECT_NEAR(pyramid.sample(0.1F, 0.1F, 50.0F, 0.0F).r, 0.5F, 1e-5F) << "the last level";
}

TEST(Pyramid, TransparentPixelsAreBlackAndOddSizesHalveRoundingUp) {
    coil::Image image{3, 1};
    for (coil::Pixel& pixel : image.pixels()) {
        pixel = {.r = 255, .g = 255, .b = 255, .a = 0};
    }
    image.pixels().front().a = 255;
    const Pyramid pyramid{image};
    ASSERT_EQ(pyramid.levels(), 3U);
    EXPECT_EQ(pyramid.level(0).at(0, 0), (Texel{.r = 1.0F, .g = 1.0F, .b = 1.0F}));
    EXPECT_EQ(pyramid.level(0).at(1, 0), Texel{});
    EXPECT_EQ(pyramid.level(1).width(), 2U);
    EXPECT_FLOAT_EQ(pyramid.level(1).at(0, 0).r, 0.5F);
}

TEST(Pyramid, AnEmptyPictureHasNoLevelsAndIsBlack) {
    EXPECT_TRUE(Pyramid{coil::Image{}}.empty());
    EXPECT_EQ(Pyramid{}.sample(0.5F, 0.5F, 0.1F, 0.1F), Texel{});
}

TEST(Texture, ImagesAreOpaqueAndLimitedToTheirRange) {
    Texture texture{1, 1, Texel{.r = 2.0F, .g = -1.0F, .b = 0.5F}};
    EXPECT_EQ(toImage(texture).pixel(0, 0), (coil::Pixel{.r = 255, .g = 0, .b = 128, .a = 255}));
}

} // namespace
