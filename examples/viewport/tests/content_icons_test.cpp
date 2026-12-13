// Card icons: area-average resampling, and surfaces kept at the icon size in pixels for the
// display scale, written with the resampled image.
#include "content_icons.hpp"
#include "content_model.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/testing/recording_render_backend.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>
#include <optional>

namespace {

using coil::Image;
using coil::Pixel;
using coil::foundation::ErrorCode;
using coil::render::SurfaceId;
using coil::render::SurfaceSize;
using coil::render::testing::RecordingRenderBackend;
using viewport_demo::ContentIcons;
using viewport_demo::ContentKind;
using viewport_demo::resampled;

/// A width x height image filled with `pixel`.
Image filled(std::uint32_t width, std::uint32_t height, Pixel pixel) {
    Image image(width, height);
    for (Pixel& each : image.pixels()) {
        each = pixel;
    }
    return image;
}

/// One row of opaque grey pixels with the given levels.
Image greys(std::initializer_list<std::uint8_t> levels) {
    Image image(static_cast<std::uint32_t>(levels.size()), 1);
    auto out = image.pixels().begin();
    for (const std::uint8_t level : levels) {
        *out++ = Pixel{.r = level, .g = level, .b = level, .a = 255};
    }
    return image;
}

/// An opaque grey pixel.
constexpr Pixel grey(std::uint8_t level) {
    return Pixel{.r = level, .g = level, .b = level, .a = 255};
}

Pixel at(const Image& image, std::uint32_t x, std::uint32_t y) {
    return image.pixel(x, y).value_or(Pixel{.r = 1, .g = 2, .b = 3, .a = 4});
}

TEST(Resampled, AveragesTheAreaEachPixelCovers) {
    const Image source = greys({0, 0, 255, 255}); // left half black, right half white
    const Image half = resampled(source, 2, 1);
    EXPECT_EQ(at(half, 0, 0), grey(0));
    EXPECT_EQ(at(half, 1, 0), grey(255));
    EXPECT_EQ(at(resampled(source, 1, 1), 0, 0), grey(128)); // 127.5 rounds up
}

TEST(Resampled, SplitsSourcePixelsThatStraddleTwoOutputPixels) {
    // 3 columns into 2: the middle one counts half for each.
    const Image two = resampled(greys({0, 90, 240}), 2, 1);
    EXPECT_EQ(at(two, 0, 0), grey(30));  // (0 x 1 + 90 x 0.5) / 1.5
    EXPECT_EQ(at(two, 1, 0), grey(190)); // (90 x 0.5 + 240 x 1) / 1.5
}

TEST(Resampled, TransparentPixelsAddNoColour) {
    Image source(2, 1);
    source.pixels().front() = Pixel{.r = 255, .g = 0, .b = 0, .a = 255};
    source.pixels().back() = Pixel{.r = 0, .g = 255, .b = 0, .a = 0}; // invisible green
    EXPECT_EQ(at(resampled(source, 1, 1), 0, 0), (Pixel{.r = 255, .g = 0, .b = 0, .a = 128}));
    EXPECT_EQ(at(resampled(filled(2, 2, Pixel{.r = 9, .g = 9, .b = 9, .a = 0}), 1, 1), 0, 0),
              Pixel{});
}

TEST(Resampled, UpscalesAndHandlesEmptySizes) {
    const Pixel colour{.r = 10, .g = 20, .b = 30, .a = 40};
    EXPECT_EQ(resampled(filled(1, 1, colour), 3, 2), filled(3, 2, colour));
    EXPECT_EQ(resampled(filled(2, 2, Pixel{}), 0, 3), Image{});
    EXPECT_EQ(resampled(Image{}, 3, 3), Image{});
}

constexpr Pixel kRed{.r = 200, .g = 0, .b = 0, .a = 255};
constexpr Pixel kBlue{.r = 0, .g = 0, .b = 200, .a = 255};

TEST(ContentIcons, MakesSurfacesAtTheIconSizeForTheScaleAndWritesThem) {
    RecordingRenderBackend renderer;
    ContentIcons icons{filled(8, 8, kRed), filled(8, 8, kBlue), 4.0F};
    EXPECT_EQ(icons.surface(ContentKind::Texture), std::nullopt);
    ASSERT_TRUE(icons.use(renderer, 1.0F));
    const std::optional<SurfaceId> texture = icons.surface(ContentKind::Texture);
    const std::optional<SurfaceId> fbx = icons.surface(ContentKind::Fbx);
    ASSERT_TRUE(texture.has_value() && fbx.has_value());
    EXPECT_NE(texture, fbx);
    const SurfaceId textureId = texture.value_or(SurfaceId{});
    EXPECT_EQ(renderer.surfaceSize(textureId).value_or(SurfaceSize{}),
              (SurfaceSize{.width = 4, .height = 4}));
    EXPECT_EQ(renderer.surfacePixels(textureId).value_or(std::nullopt),
              std::optional{filled(4, 4, kRed)});
    EXPECT_EQ(renderer.surfacePixels(fbx.value_or(SurfaceId{})).value_or(std::nullopt),
              std::optional{filled(4, 4, kBlue)});

    // A new scale remakes them in place; the same scale again does nothing.
    ASSERT_TRUE(icons.use(renderer, 1.5F));
    EXPECT_EQ(icons.surface(ContentKind::Texture), texture);
    EXPECT_EQ(renderer.surfaceSize(textureId).value_or(SurfaceSize{}),
              (SurfaceSize{.width = 6, .height = 6}));
    ASSERT_TRUE(icons.use(renderer, 1.5F));

    ASSERT_TRUE(icons.release());
    EXPECT_EQ(renderer.surfaceSize(textureId).error().code(), ErrorCode::NotFound);
    EXPECT_EQ(icons.surface(ContentKind::Fbx), std::nullopt);
}

TEST(ContentIcons, EachRendererGetsItsOwnSurfacesAndSurfaceFollowsUse) {
    RecordingRenderBackend first;
    RecordingRenderBackend second;
    ContentIcons icons{filled(8, 8, kRed), filled(8, 8, kBlue), 4.0F};
    ASSERT_TRUE(icons.use(first, 1.0F));
    const SurfaceId inFirst = icons.surface(ContentKind::Texture).value_or(SurfaceId{});
    ASSERT_TRUE(icons.use(second, 2.0F));
    const SurfaceId inSecond = icons.surface(ContentKind::Texture).value_or(SurfaceId{});
    EXPECT_EQ(second.surfaceSize(inSecond).value_or(SurfaceSize{}),
              (SurfaceSize{.width = 8, .height = 8}));
    EXPECT_EQ(second.surfacePixels(inSecond).value_or(std::nullopt),
              std::optional{filled(8, 8, kRed)});
    EXPECT_EQ(first.surfaceSize(inFirst).value_or(SurfaceSize{}),
              (SurfaceSize{.width = 4, .height = 4}))
        << "the first renderer's surfaces keep their own size";

    ASSERT_TRUE(icons.use(first, 1.0F));
    EXPECT_EQ(icons.surface(ContentKind::Texture), std::optional{inFirst});

    ASSERT_TRUE(icons.release(second));
    EXPECT_EQ(second.surfaceSize(inSecond).error().code(), ErrorCode::NotFound);
    EXPECT_TRUE(first.surfaceSize(inFirst).has_value()) << "only the released renderer's go";
    EXPECT_EQ(icons.surface(ContentKind::Texture), std::optional{inFirst});
    ASSERT_TRUE(icons.release(first));
    EXPECT_EQ(icons.surface(ContentKind::Texture), std::nullopt) << "the active one was released";
    EXPECT_TRUE(icons.release(first).has_value()) << "releasing twice does nothing";
}

} // namespace
