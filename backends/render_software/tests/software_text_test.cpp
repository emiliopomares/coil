// SPEC-0033: glyph runs in the software renderer. Expected pixels are worked out by hand from the
// fake font's solid-box glyphs (SPEC-0031 rule 12).
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>
#include <coil/render_software/software_render_backend.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <format>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using coil::ErrorCode;
using coil::Expected;
using coil::Rect;
using coil::foundation::Image;
using coil::foundation::Pixel;
using coil::render::Color;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::FontId;
using coil::render::FontRasterizer;
using coil::render::GlyphBitmap;
using coil::render::GlyphId;
using coil::render::PopClip;
using coil::render::PushClip;
using coil::render::RenderTargetDesc;
using coil::render::RenderTargetId;
using coil::render::ShapedRun;
using coil::render::testing::FakeFontDesc;
using coil::render::testing::FakeTextEngine;
using coil::render_software::SoftwareRenderBackend;

constexpr Color kBlack{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
constexpr Color kWhite{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
constexpr Color kHalfRed{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 0.5F};
constexpr Pixel kBlackPixel{.r = 0, .g = 0, .b = 0, .a = 255};
constexpr Pixel kWhitePixel{.r = 255, .g = 255, .b = 255, .a = 255};
// SPEC-0021 rule 5: red at alpha 0.5 over opaque black is (0.5, 0, 0, 1) -> (128, 0, 0, 255).
constexpr Pixel kHalfRedOnBlack{.r = 128, .g = 0, .b = 0, .a = 255};

/// The fake font of every test here: 5x10 boxes at size 10, 8 pixels above the baseline.
constexpr FakeFontDesc kFont{.advance = 0.5F, .ascent = 0.8F, .descent = 0.2F, .lineGap = 0.0F};

/// A half-open rectangle of pixels.
struct PixelBox {
    std::uint32_t x0 = 0;
    std::uint32_t x1 = 0;
    std::uint32_t y0 = 0;
    std::uint32_t y1 = 0;

    [[nodiscard]] bool contains(std::uint32_t x, std::uint32_t y) const {
        return x >= x0 && x < x1 && y >= y0 && y < y1;
    }
};

/// Counts the glyphs rasterized through it (AC-6).
class CountingRasterizer final : public FontRasterizer {
public:
    explicit CountingRasterizer(const FontRasterizer& inner)
        : m_inner(&inner) {}

    ~CountingRasterizer() override = default;
    CountingRasterizer(const CountingRasterizer&) = delete;
    CountingRasterizer& operator=(const CountingRasterizer&) = delete;
    CountingRasterizer(CountingRasterizer&&) = delete;
    CountingRasterizer& operator=(CountingRasterizer&&) = delete;

    [[nodiscard]] Expected<GlyphBitmap> rasterize(FontId font, GlyphId glyph,
                                                  float pixelSize) const override {
        ++m_calls;
        return m_inner->rasterize(font, glyph, pixelSize);
    }

    [[nodiscard]] int calls() const { return m_calls; }

private:
    const FontRasterizer* m_inner;
    mutable int m_calls = 0;
};

ShapedRun shaped(const FakeTextEngine& engine, FontId font, std::string_view text) {
    const Expected<ShapedRun> run = engine.shape(font, 10.0F, text);
    EXPECT_TRUE(run.has_value());
    return run.value_or(ShapedRun{});
}

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// A frame: a black background over 40x30 DIPs, then `runs` at their origins, in white.
DrawList textFrame(std::initializer_list<DrawGlyphRun> runs) {
    DrawList frame;
    frame.append(FillRect{.rect = rect(0.0F, 0.0F, 40.0F, 30.0F), .paint = kBlack});
    for (const DrawGlyphRun& run : runs) {
        frame.append(run);
    }
    return frame;
}

RenderTargetId target(SoftwareRenderBackend& backend, float scale) {
    const Expected<RenderTargetId> id = backend.createTarget(
        RenderTargetDesc{.size = {.width = 40.0F, .height = 30.0F}, .scale = scale});
    EXPECT_TRUE(id.has_value());
    return id.value_or(RenderTargetId{});
}

/// Submits `frame` and returns the back buffer; an empty image (and a failure) if it fails.
Image drawn(SoftwareRenderBackend& backend, RenderTargetId id, const DrawList& frame) {
    const Expected<void> submitted = backend.submit(id, frame);
    EXPECT_TRUE(submitted.has_value())
        << "submit failed: " << (submitted ? "" : std::format("{}", submitted.error()));
    return backend.backBuffer(id).value_or(Image{});
}

/// Every pixel of `image` is `expected(x, y)`; reports the first difference and the count.
::testing::AssertionResult
hasPixels(const Image& image, const std::function<Pixel(std::uint32_t, std::uint32_t)>& expected) {
    if (image.width() == 0 || image.height() == 0) {
        return ::testing::AssertionFailure() << "empty image";
    }
    int wrong = 0;
    std::string first;
    for (std::uint32_t y = 0; y < image.height(); ++y) {
        for (std::uint32_t x = 0; x < image.width(); ++x) {
            const Pixel actual = image.pixel(x, y).value_or(Pixel{});
            const Pixel want = expected(x, y);
            if (actual != want) {
                if (wrong == 0) {
                    first = std::format("({}, {}) is ({}, {}, {}, {}), expected ({}, {}, {}, {})",
                                        x, y, actual.r, actual.g, actual.b, actual.a, want.r,
                                        want.g, want.b, want.a);
                }
                ++wrong;
            }
        }
    }
    if (wrong > 0) {
        return ::testing::AssertionFailure() << wrong << " pixels differ; first: " << first;
    }
    return ::testing::AssertionSuccess();
}

/// White inside any of `boxes`, black elsewhere.
std::function<Pixel(std::uint32_t, std::uint32_t)> whiteIn(std::initializer_list<PixelBox> boxes) {
    return [list = std::vector<PixelBox>(boxes)](std::uint32_t x, std::uint32_t y) {
        for (const PixelBox& box : list) {
            if (box.contains(x, y)) {
                return kWhitePixel;
            }
        }
        return kBlackPixel;
    };
}

TEST(SoftwareText, AC2_GlyphBoxesAtTheirPositions) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    SoftwareRenderBackend backend{engine};
    const RenderTargetId id = target(backend, 1.0F);
    const Image image = drawn(backend, id,
                              textFrame({DrawGlyphRun{.origin = {.x = 2.0F, .y = 20.0F},
                                                      .run = shaped(engine, font, "AB"),
                                                      .color = kWhite}}));
    EXPECT_TRUE(hasPixels(image, whiteIn({PixelBox{.x0 = 2, .x1 = 12, .y0 = 12, .y1 = 22}})));
}

TEST(SoftwareText, AC3_GlyphsRasterizedAtTargetScale) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    SoftwareRenderBackend backend{engine};
    const RenderTargetId id = target(backend, 2.0F);
    const Image image = drawn(backend, id,
                              textFrame({DrawGlyphRun{.origin = {.x = 2.0F, .y = 20.0F},
                                                      .run = shaped(engine, font, "AB"),
                                                      .color = kWhite}}));
    EXPECT_EQ(image.width(), 80U);
    // Two 10x20 boxes (pixel size 20), tops 16 pixels above the baseline at y = 40.
    EXPECT_TRUE(hasPixels(image, whiteIn({PixelBox{.x0 = 4, .x1 = 24, .y0 = 24, .y1 = 44}})));
}

TEST(SoftwareText, AC4_PenRoundedToWholePixels) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    SoftwareRenderBackend backend{engine};
    const RenderTargetId id = target(backend, 1.0F);
    const Image image = drawn(backend, id,
                              textFrame({DrawGlyphRun{.origin = {.x = 2.4F, .y = 20.6F},
                                                      .run = shaped(engine, font, "A A"),
                                                      .color = kWhite}}));
    EXPECT_TRUE(hasPixels(image, whiteIn({PixelBox{.x0 = 2, .x1 = 7, .y0 = 13, .y1 = 23},
                                          PixelBox{.x0 = 12, .x1 = 17, .y0 = 13, .y1 = 23}})));
}

TEST(SoftwareText, AC5_GlyphsBlendAndClip) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    SoftwareRenderBackend backend{engine};
    const RenderTargetId id = target(backend, 1.0F);
    DrawList frame = textFrame({DrawGlyphRun{
        .origin = {.x = 2.0F, .y = 20.0F}, .run = shaped(engine, font, "A"), .color = kHalfRed}});
    frame.append(PushClip{.rect = rect(20.0F, 0.0F, 2.0F, 30.0F)});
    frame.append(DrawGlyphRun{
        .origin = {.x = 20.0F, .y = 20.0F}, .run = shaped(engine, font, "A"), .color = kWhite});
    frame.append(PopClip{});
    const Image image = drawn(backend, id, frame);
    const PixelBox red{.x0 = 2, .x1 = 7, .y0 = 12, .y1 = 22};
    const PixelBox clipped{.x0 = 20, .x1 = 22, .y0 = 12, .y1 = 22};
    EXPECT_TRUE(hasPixels(image, [&](std::uint32_t x, std::uint32_t y) {
        if (red.contains(x, y)) {
            return kHalfRedOnBlack;
        }
        return clipped.contains(x, y) ? kWhitePixel : kBlackPixel;
    }));
}

TEST(SoftwareText, AC6_GlyphCacheReusesAndEvicts) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    const DrawList aab = textFrame({DrawGlyphRun{
        .origin = {.x = 2.0F, .y = 20.0F}, .run = shaped(engine, font, "AAB"), .color = kWhite}});
    const DrawList ab = textFrame({DrawGlyphRun{
        .origin = {.x = 2.0F, .y = 20.0F}, .run = shaped(engine, font, "AB"), .color = kWhite}});

    // Default budget: each distinct glyph is rasterized once per pixel size.
    const CountingRasterizer counting{engine};
    SoftwareRenderBackend cached{counting};
    const RenderTargetId id = target(cached, 1.0F);
    const Image withCache = drawn(cached, id, ab);
    static_cast<void>(drawn(cached, id, aab));
    static_cast<void>(drawn(cached, id, aab));
    EXPECT_EQ(counting.calls(), 2) << "A and B, once each";
    ASSERT_TRUE(cached
                    .resizeTarget(id, RenderTargetDesc{.size = {.width = 40.0F, .height = 30.0F},
                                                       .scale = 2.0F})
                    .has_value());
    static_cast<void>(drawn(cached, id, aab));
    EXPECT_EQ(counting.calls(), 4) << "A and B again, at pixel size 20";

    // A 60-byte budget holds one 50-byte bitmap: A and B evict each other.
    const CountingRasterizer tight{engine};
    SoftwareRenderBackend small{tight, 60};
    const RenderTargetId smallId = target(small, 1.0F);
    static_cast<void>(drawn(small, smallId, ab));
    static_cast<void>(drawn(small, smallId, ab));
    EXPECT_EQ(tight.calls(), 4);

    // No budget: nothing is cached, and the pixels are the same.
    const CountingRasterizer none{engine};
    SoftwareRenderBackend uncached{none, 0};
    const RenderTargetId uncachedId = target(uncached, 1.0F);
    const Image withoutCache = drawn(uncached, uncachedId, ab);
    static_cast<void>(drawn(uncached, uncachedId, ab));
    EXPECT_EQ(none.calls(), 4);
    EXPECT_TRUE(hasPixels(withCache, whiteIn({PixelBox{.x0 = 2, .x1 = 12, .y0 = 12, .y1 = 22}})));
    EXPECT_EQ(withoutCache, withCache);
}

TEST(SoftwareText, AC7_RasterizerErrorFailsSubmit) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    SoftwareRenderBackend backend{engine};
    const RenderTargetId id = target(backend, 1.0F);
    const DrawList shown = textFrame({DrawGlyphRun{
        .origin = {.x = 2.0F, .y = 20.0F}, .run = shaped(engine, font, "A"), .color = kWhite}});
    ASSERT_TRUE(backend.submit(id, shown).has_value());
    ASSERT_TRUE(backend.present(id).has_value());
    const Image front = backend.frontBuffer(id).value_or(Image{});
    ASSERT_TRUE(hasPixels(front, whiteIn({PixelBox{.x0 = 2, .x1 = 7, .y0 = 12, .y1 = 22}})));

    ShapedRun unknown = shaped(engine, font, "A");
    unknown.font = FontId{999};
    const Expected<void> submitted = backend.submit(
        id, textFrame({DrawGlyphRun{
                .origin = {.x = 2.0F, .y = 20.0F}, .run = unknown, .color = kWhite}}));
    ASSERT_FALSE(submitted.has_value()) << "a glyph of an unknown font was drawn";
    EXPECT_EQ(submitted.error().code(), ErrorCode::NotFound);
    EXPECT_EQ(backend.frontBuffer(id).value_or(Image{}), front);
}

TEST(SoftwareText, AC8_NoRasterizerFailsGlyphFrames) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    SoftwareRenderBackend backend;
    const RenderTargetId id = target(backend, 1.0F);
    const Expected<void> submitted =
        backend.submit(id, textFrame({DrawGlyphRun{.origin = {.x = 2.0F, .y = 20.0F},
                                                   .run = shaped(engine, font, "A"),
                                                   .color = kWhite}}));
    ASSERT_FALSE(submitted.has_value()) << "text drawn without a rasterizer";
    EXPECT_EQ(submitted.error().code(), ErrorCode::Unavailable);

    // Shapes still draw.
    const Image shapes = drawn(backend, id, textFrame({}));
    EXPECT_TRUE(hasPixels(shapes, whiteIn({})));
}

/// A rasterizer whose only glyph is three pixels in a row: red, half-transparent green and nothing.
class ColorGlyph final : public FontRasterizer {
public:
    [[nodiscard]] Expected<GlyphBitmap> rasterize(FontId /*font*/, GlyphId /*glyph*/,
                                                  float /*pixelSize*/) const override {
        return GlyphBitmap{.width = 3,
                           .height = 1,
                           .left = 1,
                           .top = 1,
                           .coverage = {},
                           .colors = {{.r = 255, .g = 0, .b = 0, .a = 255},
                                      {.r = 0, .g = 255, .b = 0, .a = 128},
                                      {}}};
    }
};

TEST(SoftwareText, GlyphsWithColorsKeepThemAndTakeTheTextsAlpha) {
    const ColorGlyph glyphs;
    SoftwareRenderBackend backend{glyphs};
    const RenderTargetId id = target(backend, 1.0F);
    const ShapedRun run{.font = FontId{.value = 1},
                        .size = 10.0F,
                        .glyphs = {{.glyph = {.value = 1}, .position = {}, .font = {.value = 2}}},
                        .advance = 4.0F};
    const Image image = drawn(
        backend, id,
        textFrame(
            {DrawGlyphRun{.origin = {.x = 4.0F, .y = 5.0F}, .run = run, .color = kWhite},
             DrawGlyphRun{.origin = {.x = 4.0F, .y = 15.0F}, .run = run, .color = kHalfRed}}));
    EXPECT_EQ(image.pixel(5, 4), (Pixel{.r = 255, .g = 0, .b = 0, .a = 255}));
    EXPECT_EQ(image.pixel(6, 4), (Pixel{.r = 0, .g = 128, .b = 0, .a = 255}));
    EXPECT_EQ(image.pixel(7, 4), kBlackPixel);
    EXPECT_EQ(image.pixel(5, 14), kHalfRedOnBlack) << "half of it";
    EXPECT_EQ(image.pixel(6, 14), (Pixel{.r = 0, .g = 64, .b = 0, .a = 255})) << "no red";
}

} // namespace
