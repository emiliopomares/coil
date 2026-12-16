// render_software's GPU surfaces: images the application writes, shown by DrawSurface with the
// nearest-pixel mapping and area-covered edges (ADR-0020 slice 5).
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render_software/software_render_backend.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

namespace {

using coil::Image;
using coil::Pixel;
using coil::Rect;
using coil::foundation::ErrorCode;
using coil::render::Color;
using coil::render::DrawCommand;
using coil::render::DrawList;
using coil::render::DrawSurface;
using coil::render::FillRect;
using coil::render::PopClip;
using coil::render::PushClip;
using coil::render::RenderTargetDesc;
using coil::render::RenderTargetId;
using coil::render::SurfaceId;
using coil::render::SurfaceSize;
using coil::render_software::SoftwareRenderBackend;

/// Sets pixel (x, y) of `image`. Precondition: inside the image.
void put(Image& image, std::uint32_t x, std::uint32_t y, Pixel pixel) {
    *std::next(image.pixels().begin(), (static_cast<std::ptrdiff_t>(y) * image.width()) + x) =
        pixel;
}

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// A `width` x `height` image whose pixel (x, y) is opaque (40x, 40y, 100).
Image checker(std::uint32_t width, std::uint32_t height) {
    Image image{width, height};
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            put(image, x, y,
                Pixel{.r = static_cast<std::uint8_t>(40 * x),
                      .g = static_cast<std::uint8_t>(40 * y),
                      .b = 100,
                      .a = 255});
        }
    }
    return image;
}

/// A surface of `image`'s size holding it.
SurfaceId surfaceOf(SoftwareRenderBackend& backend, const Image& image) {
    const auto id =
        backend.createSurface(SurfaceSize{.width = image.width(), .height = image.height()});
    EXPECT_TRUE(id.has_value());
    EXPECT_TRUE(backend.writeSurface(id.value_or(SurfaceId{}), image).has_value());
    return id.value_or(SurfaceId{});
}

/// `commands` drawn on a `width` x `height` DIP target at `scale`: the back buffer.
Image draw(SoftwareRenderBackend& backend, float width, float height, float scale,
           const std::vector<DrawCommand>& commands) {
    const auto target = backend.createTarget(
        RenderTargetDesc{.size = {.width = width, .height = height}, .scale = scale});
    EXPECT_TRUE(target.has_value());
    DrawList frame;
    for (const DrawCommand& command : commands) {
        frame.append(command);
    }
    EXPECT_TRUE(backend.submit(target.value_or(RenderTargetId{}), frame).has_value());
    return backend.backBuffer(target.value_or(RenderTargetId{})).value_or(Image{});
}

TEST(SoftwareSurface, SurfacesAreCreatedResizedWrittenAndDestroyed) {
    SoftwareRenderBackend backend;
    const auto first = backend.createSurface(SurfaceSize{.width = 2, .height = 2});
    const auto second = backend.createSurface(SurfaceSize{});
    ASSERT_TRUE(first.has_value() && second.has_value());
    EXPECT_NE(*first, *second);

    EXPECT_EQ(backend.writeSurface(*first, checker(3, 2)).error().code(),
              ErrorCode::InvalidArgument);
    EXPECT_TRUE(backend.resizeSurface(*first, SurfaceSize{.width = 3, .height = 2}).has_value());
    EXPECT_TRUE(backend.writeSurface(*first, checker(3, 2)).has_value());
    EXPECT_TRUE(backend.destroySurface(*first).has_value());

    const SurfaceId gone = *first;
    EXPECT_EQ(backend.destroySurface(gone).error().code(), ErrorCode::NotFound);
    EXPECT_EQ(backend.resizeSurface(gone, SurfaceSize{}).error().code(), ErrorCode::NotFound);
    EXPECT_EQ(backend.writeSurface(gone, Image{}).error().code(), ErrorCode::NotFound);
}

TEST(SoftwareSurface, ASurfaceTheSizeOfItsRectShowsItsPixels) {
    SoftwareRenderBackend backend;
    const Image image = checker(4, 3);
    const SurfaceId surface = surfaceOf(backend, image);
    EXPECT_EQ(
        draw(backend, 4, 3, 1.0F, {DrawSurface{.rect = rect(0, 0, 4, 3), .surface = surface}}),
        image);
    // The same at display scale 2: a 2 x 1.5 DIP rect is 4 x 3 pixels.
    EXPECT_EQ(draw(backend, 2, 1.5F, 2.0F,
                   {DrawSurface{.rect = rect(0, 0, 2, 1.5F), .surface = surface}}),
              image);
}

TEST(SoftwareSurface, AStretchedSurfaceShowsTheNearestPixel) {
    SoftwareRenderBackend backend;
    const Image small = checker(2, 2);
    const SurfaceId surface = surfaceOf(backend, small);
    const Image shown =
        draw(backend, 4, 4, 1.0F, {DrawSurface{.rect = rect(0, 0, 4, 4), .surface = surface}});
    for (std::uint32_t y = 0; y < 4; ++y) {
        for (std::uint32_t x = 0; x < 4; ++x) {
            EXPECT_EQ(shown.pixel(x, y), small.pixel(x / 2, y / 2)) << x << "," << y;
        }
    }
}

TEST(SoftwareSurface, EdgesAreCoveredByAreaAndClipsApply) {
    SoftwareRenderBackend backend;
    Image red{1, 1};
    put(red, 0, 0, Pixel{.r = 255, .g = 0, .b = 0, .a = 255});
    const SurfaceId surface = surfaceOf(backend, red);
    const Image shown =
        draw(backend, 4, 2, 1.0F,
             {DrawSurface{.rect = rect(0.5F, 0, 2, 1), .surface = surface},
              PushClip{.rect = rect(0, 1, 1.5F, 1)},
              DrawSurface{.rect = rect(0, 1, 4, 1), .surface = surface}, PopClip{}});
    const Pixel half{.r = 255, .g = 0, .b = 0, .a = 128};
    const Pixel full{.r = 255, .g = 0, .b = 0, .a = 255};
    EXPECT_EQ(shown.pixel(0, 0), half);
    EXPECT_EQ(shown.pixel(1, 0), full);
    EXPECT_EQ(shown.pixel(2, 0), half);
    EXPECT_EQ(shown.pixel(3, 0), Pixel{});
    EXPECT_EQ(shown.pixel(0, 1), full);
    EXPECT_EQ(shown.pixel(1, 1), half);
    EXPECT_EQ(shown.pixel(2, 1), Pixel{});
}

TEST(SoftwareSurface, APartIsStretchedWithoutItsNeighbours) {
    SoftwareRenderBackend backend;
    const Image image = checker(4, 3);
    const SurfaceId surface = surfaceOf(backend, image);
    for (const bool smooth : {false, true}) {
        const Image shown =
            draw(backend, 4, 4, 1.0F,
                 {DrawSurface{.rect = rect(0, 0, 4, 4),
                              .surface = surface,
                              .view = {.part = rect(2, 1, 1, 1), .smooth = smooth}}});
        for (const Pixel& pixel : shown.pixels()) {
            EXPECT_EQ(pixel, image.pixel(2, 1).value_or(Pixel{}));
        }
    }
}

TEST(SoftwareSurface, ATintMultipliesColourAndOpacity) {
    SoftwareRenderBackend backend;
    Image white{1, 1};
    put(white, 0, 0, Pixel{.r = 255, .g = 255, .b = 255, .a = 255});
    const SurfaceId surface = surfaceOf(backend, white);
    const Image shown = draw(
        backend, 1, 1, 1.0F,
        {DrawSurface{.rect = rect(0, 0, 1, 1),
                     .surface = surface,
                     .view = {.part = {}, .tint = {.r = 1.0F, .g = 0.4F, .b = 0.0F, .a = 0.2F}}}});
    EXPECT_EQ(shown.pixel(0, 0), (Pixel{.r = 255, .g = 102, .b = 0, .a = 51}));
}

TEST(SoftwareSurface, SmoothingMixesNeighbouringPixels) {
    SoftwareRenderBackend backend;
    Image ramp{2, 1};
    put(ramp, 0, 0, Pixel{.r = 0, .g = 0, .b = 0, .a = 255});
    put(ramp, 1, 0, Pixel{.r = 200, .g = 0, .b = 0, .a = 255});
    const SurfaceId surface = surfaceOf(backend, ramp);
    const Image shown = draw(backend, 4, 1, 1.0F,
                             {DrawSurface{.rect = rect(0, 0, 4, 1),
                                          .surface = surface,
                                          .view = {.part = {}, .smooth = true}}});
    std::vector<int> reds;
    for (const Pixel& pixel : shown.pixels()) {
        reds.push_back(pixel.r);
    }
    EXPECT_EQ(reds, (std::vector<int>{0, 50, 150, 200}));
}

TEST(SoftwareSurface, TranslucentSurfacePixelsBlendOverWhatIsBelow) {
    SoftwareRenderBackend backend;
    Image halfBlue{1, 1};
    put(halfBlue, 0, 0, Pixel{.r = 0, .g = 0, .b = 255, .a = 128});
    const SurfaceId surface = surfaceOf(backend, halfBlue);
    const Image shown = draw(backend, 1, 1, 1.0F,
                             {FillRect{.rect = rect(0, 0, 1, 1),
                                       .paint = Color{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}},
                              DrawSurface{.rect = rect(0, 0, 1, 1), .surface = surface}});
    EXPECT_EQ(shown.pixel(0, 0), (Pixel{.r = 127, .g = 0, .b = 128, .a = 255}));
}

TEST(SoftwareSurface, AnUnknownSurfaceFailsTheFrameAndAnEmptyOneDrawsNothing) {
    SoftwareRenderBackend backend;
    const auto empty = backend.createSurface(SurfaceSize{.width = 0, .height = 5});
    ASSERT_TRUE(empty.has_value());
    EXPECT_EQ(draw(backend, 2, 2, 1.0F, {DrawSurface{.rect = rect(0, 0, 2, 2), .surface = *empty}}),
              Image(2, 2));

    const auto target =
        backend.createTarget(RenderTargetDesc{.size = {.width = 2, .height = 2}, .scale = 1.0F});
    ASSERT_TRUE(target.has_value());
    DrawList first;
    first.append(FillRect{.rect = rect(0, 0, 2, 2), .paint = Color{.r = 1.0F, .a = 1.0F}});
    ASSERT_TRUE(backend.submit(*target, first).has_value());
    const Image before = backend.backBuffer(*target).value_or(Image{});
    DrawList second;
    second.append(FillRect{.rect = rect(0, 0, 1, 1), .paint = Color{.g = 1.0F, .a = 1.0F}});
    second.append(DrawSurface{.rect = rect(0, 0, 2, 2), .surface = SurfaceId{.value = 99}});
    const auto submitted = backend.submit(*target, second);
    ASSERT_FALSE(submitted.has_value());
    EXPECT_EQ(submitted.error().code(), ErrorCode::NotFound);
    EXPECT_EQ(backend.backBuffer(*target).value_or(Image{}), before);
}

} // namespace
