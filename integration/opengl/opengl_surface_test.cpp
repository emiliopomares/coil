// GPU surfaces on render_opengl (ADR-0020 slice 5): the application draws into a surface's
// framebuffer, and DrawSurface shows it exactly as render_software shows the same pixels, within
// 1 per channel (decision 7).
#include "gl_harness.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/render_backend_contract.hpp>
#include <coil/render/surface.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>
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
using coil::foundation::ErrorCode;
using coil::render::captureNow;
using coil::render::Color;
using coil::render::DrawCommand;
using coil::render::DrawList;
using coil::render::DrawSurface;
using coil::render::FillRect;
using coil::render::FillRoundedRect;
using coil::render::PopClip;
using coil::render::PushClip;
using coil::render::RenderBackend;
using coil::render::SurfaceId;
using coil::render::SurfaceSize;
using coil::render::targetDesc;
using coil::render_opengl::GlSurface;

// The GL calls the test makes as the application, typed as the GL specification declares them.
using GlEnum = std::uint32_t;
using GlUint = std::uint32_t;
using GlInt = std::int32_t;
constexpr GlEnum kTexture2d = 0x0DE1;
constexpr GlEnum kRgba = 0x1908;
constexpr GlEnum kUnsignedByte = 0x1401;
constexpr GlEnum kFramebuffer = 0x8D40;
constexpr GlEnum kUnpackAlignment = 0x0CF5;
constexpr GlEnum kColorBufferBit = 0x4000;

struct App {
    using BindFn = void (*)(GlEnum, GlUint);
    using SubImageFn = void (*)(GlEnum, GlInt, GlInt, GlInt, GlInt, GlInt, GlEnum, GlEnum,
                                const void*);
    using StoreFn = void (*)(GlEnum, GlInt);
    using ClearColorFn = void (*)(float, float, float, float);
    using ClearFn = void (*)(GlUint);
    using ViewportFn = void (*)(GlInt, GlInt, GlInt, GlInt);

    BindFn bindTexture = gpu_tests::GlHarness::glFunction<BindFn>("glBindTexture");
    SubImageFn texSubImage2D = gpu_tests::GlHarness::glFunction<SubImageFn>("glTexSubImage2D");
    StoreFn pixelStorei = gpu_tests::GlHarness::glFunction<StoreFn>("glPixelStorei");
    BindFn bindFramebuffer = gpu_tests::GlHarness::glFunction<BindFn>("glBindFramebuffer");
    ClearColorFn clearColor = gpu_tests::GlHarness::glFunction<ClearColorFn>("glClearColor");
    ClearFn clear = gpu_tests::GlHarness::glFunction<ClearFn>("glClear");
    ViewportFn viewport = gpu_tests::GlHarness::glFunction<ViewportFn>("glViewport");

    /// Copies `image` (row 0 on top) into the surface's texture, whose row 0 is at the bottom.
    void upload(const GlSurface& surface, const Image& image) const {
        std::vector<Pixel> flipped;
        flipped.reserve(image.pixels().size());
        for (std::uint32_t row = image.height(); row-- > 0;) {
            for (std::uint32_t x = 0; x < image.width(); ++x) {
                flipped.push_back(image.pixel(x, row).value_or(Pixel{}));
            }
        }
        bindTexture(kTexture2d, surface.texture);
        pixelStorei(kUnpackAlignment, 1);
        texSubImage2D(kTexture2d, 0, 0, 0, static_cast<GlInt>(image.width()),
                      static_cast<GlInt>(image.height()), kRgba, kUnsignedByte, flipped.data());
        bindTexture(kTexture2d, 0);
    }
};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// A `width` x `height` image with distinct pixels; translucent in its last column.
Image pattern(std::uint32_t width, std::uint32_t height) {
    Image image{width, height};
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            image.pixels()[(y * width) + x] =
                Pixel{.r = static_cast<std::uint8_t>((37 * x) % 256),
                      .g = static_cast<std::uint8_t>((53 * y) % 256),
                      .b = static_cast<std::uint8_t>((11 * (x + y)) % 256),
                      .a = static_cast<std::uint8_t>(x + 1 == width ? 128 : 255)};
        }
    }
    return image;
}

/// `commands` drawn and presented on a fresh target: the capture.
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
    const auto submitted = backend.submit(*id, frame);
    EXPECT_TRUE(submitted.has_value()) << std::format("{}", submitted.error());
    EXPECT_TRUE(backend.present(*id).has_value());
    const auto captured = captureNow(backend, *id);
    EXPECT_TRUE(captured.has_value());
    return captured ? captured->image : Image{};
}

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

/// Two surfaces with the same pixels in both renderers, and a scene drawing them.
struct Scene {
    float width;
    float height;
    float scale;
    std::vector<DrawCommand> (*commands)(SurfaceId first, SurfaceId second);
};

void expectParity(const Scene& scene) {
    auto harness = gpu_tests::GlHarness::create();
    ASSERT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
    auto& gl = (*harness)->renderer();
    coil::render_software::SoftwareRenderBackend software;
    const Image firstImage = pattern(6, 4);
    const Image secondImage = pattern(3, 5);
    const App app;

    std::vector<SurfaceId> glIds;
    std::vector<SurfaceId> swIds;
    for (const Image* image : {&firstImage, &secondImage}) {
        const SurfaceSize size{.width = image->width(), .height = image->height()};
        const auto glId = gl.createSurface(size);
        const auto swId = software.createSurface(size);
        ASSERT_TRUE(glId.has_value() && swId.has_value());
        const auto handles = gl.glSurface(*glId);
        ASSERT_TRUE(handles.has_value());
        app.upload(*handles, *image);
        ASSERT_TRUE(software.writeSurface(*swId, *image).has_value());
        glIds.push_back(*glId);
        swIds.push_back(*swId);
    }
    const Image reference = renderOn(software, scene.width, scene.height, scene.scale,
                                     scene.commands(swIds.at(0), swIds.at(1)));
    const Image drawn = renderOn(gl, scene.width, scene.height, scene.scale,
                                 scene.commands(glIds.at(0), glIds.at(1)));
    EXPECT_TRUE(matches(drawn, reference));
}

constexpr Color kRed{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
constexpr Color kHalfTeal{.r = 0.1F, .g = 0.7F, .b = 0.6F, .a = 0.5F};

TEST(OpenGlSurface, OneToOneAndStretchedMatchSoftware) {
    expectParity(Scene{.width = 40,
                       .height = 30,
                       .scale = 1.0F,
                       .commands = [](SurfaceId first, SurfaceId second) {
                           return std::vector<DrawCommand>{
                               FillRect{.rect = rect(0, 0, 40, 30), .paint = kRed},
                               DrawSurface{.rect = rect(1, 1, 6, 4), .surface = first},
                               DrawSurface{.rect = rect(10, 2, 24, 16), .surface = first},
                               DrawSurface{.rect = rect(2, 12, 6, 15), .surface = second}};
                       }});
}

TEST(OpenGlSurface, FractionalClippedInterleavedAndScaledMatchSoftware) {
    expectParity(
        Scene{.width = 32,
              .height = 24,
              .scale = 2.0F,
              .commands = [](SurfaceId first, SurfaceId second) {
                  return std::vector<DrawCommand>{
                      FillRect{.rect = rect(0.25F, 0.5F, 20, 10), .paint = kRed},
                      DrawSurface{.rect = rect(1.25F, 1.75F, 12.5F, 8.25F), .surface = first},
                      FillRoundedRect{.rect = rect(4, 4, 14, 10),
                                      .radii = coil::render::CornerRadii::all(3),
                                      .paint = kHalfTeal},
                      PushClip{.rect = rect(15.5F, 2.25F, 10, 15)},
                      DrawSurface{.rect = rect(12, 0, 18, 22), .surface = second},
                      PopClip{},
                      FillRect{.rect = rect(20, 18, 10, 4), .paint = kHalfTeal}};
              }});
}

TEST(OpenGlSurface, PartsTintsAndSmoothingMatchSoftware) {
    expectParity(Scene{
        .width = 48,
        .height = 30,
        .scale = 1.5F,
        .commands = [](SurfaceId first, SurfaceId second) {
            return std::vector<DrawCommand>{
                FillRect{.rect = rect(0, 0, 48, 30), .paint = kRed},
                DrawSurface{.rect = rect(1, 1, 13, 9),
                            .surface = first,
                            .view = {.part = rect(1, 1, 3, 2)}},
                DrawSurface{.rect = rect(16.5F, 1, 14, 12),
                            .surface = first,
                            .view = {.part = {}, .tint = kHalfTeal}},
                DrawSurface{.rect = rect(2, 12, 12, 17),
                            .surface = second,
                            .view = {.part = {}, .smooth = true}},
                DrawSurface{.rect = rect(18, 15, 25, 13),
                            .surface = first,
                            .view = {.part = rect(2, 1, 9, 2), .tint = kHalfTeal, .smooth = true}}};
        }});
}

TEST(OpenGlSurface, WhatTheApplicationDrawsIsShown) {
    auto harness = gpu_tests::GlHarness::create();
    ASSERT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
    auto& gl = (*harness)->renderer();
    const auto surface = gl.createSurface(SurfaceSize{.width = 8, .height = 8});
    ASSERT_TRUE(surface.has_value());
    const auto handles = gl.glSurface(*surface);
    ASSERT_TRUE(handles.has_value());
    EXPECT_NE(handles->framebuffer, 0U);
    EXPECT_EQ(handles->width, 8U);

    const App app;
    app.bindFramebuffer(kFramebuffer, handles->framebuffer);
    app.viewport(0, 0, 8, 8);
    app.clearColor(0.0F, 1.0F, 0.0F, 1.0F);
    app.clear(kColorBufferBit);
    app.bindFramebuffer(kFramebuffer, 0);

    const Image shown =
        renderOn(gl, 4, 4, 1.0F, {DrawSurface{.rect = rect(0, 0, 4, 4), .surface = *surface}});
    ASSERT_EQ(shown.width(), 4U);
    for (const Pixel pixel : shown.pixels()) {
        EXPECT_EQ(pixel, (Pixel{.r = 0, .g = 255, .b = 0, .a = 255}));
    }
}

TEST(OpenGlSurface, WrittenPixelsAreShownLikeSoftware) {
    auto harness = gpu_tests::GlHarness::create();
    ASSERT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
    RenderBackend& gl = (*harness)->renderer();
    coil::render_software::SoftwareRenderBackend software;
    const Image image = pattern(5, 3);
    const SurfaceSize size{.width = 5, .height = 3};
    const auto glId = gl.createSurface(size);
    const auto swId = software.createSurface(size);
    ASSERT_TRUE(glId.has_value() && swId.has_value());
    ASSERT_TRUE(gl.writeSurface(*glId, image).has_value()); // through the port, no GL calls
    ASSERT_TRUE(software.writeSurface(*swId, image).has_value());
    const auto scene = [](SurfaceId id) {
        return std::vector<DrawCommand>{FillRect{.rect = rect(0, 0, 20, 12), .paint = kRed},
                                        DrawSurface{.rect = rect(1, 1, 5, 3), .surface = id},
                                        DrawSurface{.rect = rect(8, 2, 10, 9), .surface = id}};
    };
    EXPECT_TRUE(matches(renderOn(gl, 20, 12, 1.0F, scene(*glId)),
                        renderOn(software, 20, 12, 1.0F, scene(*swId))));

    EXPECT_EQ(gl.writeSurface(*glId, pattern(3, 5)).error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(gl.writeSurface(SurfaceId{.value = 99}, image).error().code(), ErrorCode::NotFound);
    const auto empty = gl.createSurface(SurfaceSize{});
    ASSERT_TRUE(empty.has_value());
    EXPECT_TRUE(gl.writeSurface(*empty, Image{}).has_value());
}

TEST(OpenGlSurface, ResizingClearsDestroyingForgetsAndUnknownSurfacesFailTheFrame) {
    auto harness = gpu_tests::GlHarness::create();
    ASSERT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
    auto& gl = (*harness)->renderer();
    const auto surface = gl.createSurface(SurfaceSize{.width = 4, .height = 4});
    ASSERT_TRUE(surface.has_value());
    ASSERT_TRUE(gl.resizeSurface(*surface, SurfaceSize{.width = 0, .height = 3}).has_value());
    EXPECT_EQ(gl.glSurface(*surface), GlSurface{});
    ASSERT_TRUE(gl.resizeSurface(*surface, SurfaceSize{.width = 5, .height = 3}).has_value());
    const auto resized = gl.glSurface(*surface);
    ASSERT_TRUE(resized.has_value());
    EXPECT_EQ(resized->width, 5U);
    EXPECT_EQ(resized->height, 3U);
    const Image shown =
        renderOn(gl, 5, 3, 1.0F, {DrawSurface{.rect = rect(0, 0, 5, 3), .surface = *surface}});
    EXPECT_EQ(shown, Image(5, 3)); // transparent after a resize

    ASSERT_TRUE(gl.destroySurface(*surface).has_value());
    EXPECT_EQ(gl.glSurface(*surface).error().code(), ErrorCode::NotFound);
    EXPECT_EQ(gl.destroySurface(*surface).error().code(), ErrorCode::NotFound);
    const auto target = gl.createTarget(targetDesc(4, 4, 1.0F));
    ASSERT_TRUE(target.has_value());
    DrawList frame;
    frame.append(DrawSurface{.rect = rect(0, 0, 4, 4), .surface = *surface});
    const auto submitted = gl.submit(*target, frame);
    ASSERT_FALSE(submitted.has_value());
    EXPECT_EQ(submitted.error().code(), ErrorCode::NotFound);
}

} // namespace
