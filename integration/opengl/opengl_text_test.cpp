// render_opengl draws text as render_software does (ADR-0020 slice 2): real FreeType glyphs,
// shaped by HarfBuzz, at several sizes and scales, over shapes, under clips.
#include "gl_harness.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/render_backend_contract.hpp>
#include <coil/render/text.hpp>
#include <coil/render_software/software_render_backend.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using coil::Image;
using coil::Pixel;
using coil::Rect;
using coil::render::captureNow;
using coil::render::Color;
using coil::render::DrawCommand;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::FontId;
using coil::render::PopClip;
using coil::render::PushClip;
using coil::render::RenderBackend;
using coil::render::targetDesc;

constexpr Color kText{.r = 0.96F, .g = 0.96F, .b = 0.96F, .a = 1.0F};
constexpr Color kHalfGreen{.r = 0.2F, .g = 0.9F, .b = 0.3F, .a = 0.5F};
constexpr Color kBackground{.r = 0.12F, .g = 0.12F, .b = 0.14F, .a = 1.0F};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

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
    EXPECT_TRUE(submitted.has_value()) << (submitted ? "" : std::format("{}", submitted.error()));
    EXPECT_TRUE(backend.present(*id).has_value());
    const auto captured = captureNow(backend, *id);
    EXPECT_TRUE(captured.has_value());
    return captured ? captured->image : Image{};
}

/// Every pixel within `tolerance` per channel; names the first misses.
::testing::AssertionResult matches(const Image& gl, const Image& reference, int tolerance) {
    if (gl.width() != reference.width() || gl.height() != reference.height()) {
        return ::testing::AssertionFailure() << "sizes differ";
    }
    int misses = 0;
    std::string first;
    for (std::uint32_t y = 0; y < gl.height(); ++y) {
        for (std::uint32_t x = 0; x < gl.width(); ++x) {
            const Pixel a = gl.pixel(x, y).value_or(Pixel{});
            const Pixel b = reference.pixel(x, y).value_or(Pixel{});
            const auto near = [tolerance](std::uint8_t p, std::uint8_t q) {
                return std::abs(p - q) <= tolerance;
            };
            if (!(near(a.r, b.r) && near(a.g, b.g) && near(a.b, b.b) && near(a.a, b.a)) &&
                ++misses <= 5) {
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

/// A FreeType engine with the default font, and both renderers drawing with it.
struct TextHarness {
    TextHarness() {
        auto created = coil::text_freetype::createFreeTypeTextEngine();
        EXPECT_TRUE(created.has_value());
        if (!created) {
            return;
        }
        engine = std::move(*created);
        const auto loaded = engine->loadFont(coil::text_freetype::defaultFontData());
        EXPECT_TRUE(loaded.has_value());
        font = loaded.value_or(FontId{});
    }

    /// `text` shaped at `size`, drawn with its baseline origin at `origin`.
    [[nodiscard]] DrawGlyphRun run(std::string_view text, float size, coil::Point origin,
                                   Color color) const {
        const auto shaped = engine->shape(font, size, text);
        EXPECT_TRUE(shaped.has_value());
        return DrawGlyphRun{
            .origin = origin, .run = shaped.value_or(coil::render::ShapedRun{}), .color = color};
    }

    void expectParity(float width, float height, float scale,
                      const std::vector<DrawCommand>& commands) const {
        auto harness = gpu_tests::GlHarness::create(engine.get());
        ASSERT_TRUE(harness.has_value()) << std::format("no GL context: {}", harness.error());
        coil::render_software::SoftwareRenderBackend software{*engine};
        const Image reference = renderOn(software, width, height, scale, commands);
        const Image gl = renderOn((*harness)->renderer(), width, height, scale, commands);
        EXPECT_TRUE(matches(gl, reference, 1));
    }

    std::unique_ptr<coil::text_freetype::FreeTypeTextEngine> engine;
    FontId font;
};

TEST(OpenGlText, LabelsOnABackground) {
    const TextHarness h;
    h.expectParity(200.0F, 60.0F, 1.0F,
                   {FillRect{.rect = rect(0.0F, 0.0F, 200.0F, 60.0F), .paint = kBackground},
                    h.run("Clicked 42 times", 16.0F, {.x = 8.3F, .y = 24.6F}, kText),
                    h.run("Outliner | Inspector", 11.0F, {.x = 4.0F, .y = 48.0F}, kText)});
}

TEST(OpenGlText, TranslucentTextOnATransparentTarget) {
    const TextHarness h;
    h.expectParity(120.0F, 40.0F, 1.0F,
                   {h.run("Hello, GPU!", 20.0F, {.x = 2.0F, .y = 28.0F}, kHalfGreen)});
}

TEST(OpenGlText, ClippedTextAtDisplayScale) {
    const TextHarness h;
    h.expectParity(120.0F, 40.0F, 2.0F,
                   {FillRect{.rect = rect(0.0F, 0.0F, 120.0F, 40.0F), .paint = kBackground},
                    PushClip{.rect = rect(10.25F, 5.0F, 60.5F, 30.0F)},
                    h.run("Viewport 1920x1080", 14.0F, {.x = 4.0F, .y = 24.0F}, kText), PopClip{}});
}

/// A picture whose colours and alpha all differ.
coil::Expected<Image> gradient(std::span<const std::byte> /*png*/) {
    Image image{16, 16};
    std::uint32_t index = 0;
    for (Pixel& pixel : image.pixels()) {
        const auto x = static_cast<std::uint8_t>((index % 16U) * 17U);
        const auto y = static_cast<std::uint8_t>((index / 16U) * 17U);
        pixel = {.r = x, .g = y, .b = 90, .a = static_cast<std::uint8_t>(255U - (y / 2U))};
        ++index;
    }
    return image;
}

TEST(OpenGlText, GlyphsInTheirOwnColors) {
    const TextHarness h;
    const auto pictures =
        h.engine->loadFontFile(std::string{COIL_TEXT_FREETYPE_TEST_DATA} + "/pictures.ttf");
    ASSERT_TRUE(pictures.has_value());
    h.engine->setFallbacks({*pictures});
    h.engine->setPngDecoder(gradient);
    const std::string_view text = "a\xF0\x9F\x98\x81 b\xF0\x9F\x98\x81"; // U+1F601, twice
    h.expectParity(120.0F, 40.0F, 1.0F,
                   {FillRect{.rect = rect(0.0F, 0.0F, 120.0F, 40.0F), .paint = kBackground},
                    h.run(text, 20.0F, {.x = 4.0F, .y = 28.0F}, kText)});
    h.expectParity(120.0F, 40.0F, 2.0F,
                   {PushClip{.rect = rect(10.25F, 5.0F, 60.5F, 30.0F)},
                    h.run(text, 20.0F, {.x = 4.0F, .y = 28.0F}, kHalfGreen), PopClip{}});
}

} // namespace
