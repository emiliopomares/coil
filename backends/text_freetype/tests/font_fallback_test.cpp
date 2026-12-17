// Characters that the text's font lacks, and glyphs in their own colours. The fonts are made by
// data/make_fonts.py.
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/text.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using coil::ErrorCode;
using coil::Expected;
using coil::Image;
using coil::Pixel;
using coil::render::FontId;
using coil::render::GlyphBitmap;
using coil::render::ShapedGlyph;
using coil::render::ShapedRun;
using coil::text_freetype::FreeTypeTextEngine;

constexpr std::string_view kHan = "\xE4\xB8\x80";       // U+4E00, in boxes
constexpr std::string_view kUmbrella = "\xE2\x98\x82";  // U+2602, in boxes and pictures, not Inter
constexpr std::string_view kEmojiForm = "\xEF\xB8\x8F"; // U+FE0F
constexpr std::string_view kFace = "\xF0\x9F\x98\x80";  // U+1F600, in layers
constexpr std::string_view kGrin = "\xF0\x9F\x98\x81";  // U+1F601, in pictures
constexpr std::string_view kNobodys = "\xF3\xB0\x80\x80";

/// An engine with Inter and, as its fallbacks, the test fonts.
struct Fonts {
    Fonts() {
        auto made = coil::text_freetype::createFreeTypeTextEngine();
        if (!made) {
            ADD_FAILURE() << made.error().message();
            return;
        }
        engine = std::move(*made);
        inter = engine->loadFont(coil::text_freetype::defaultFontData()).value_or(FontId{});
        boxes = load("boxes.ttf");
        layers = load("layers.ttf");
        pictures = load("pictures.ttf");
        engine->setFallbacks({boxes, layers, pictures});
    }

    [[nodiscard]] FontId load(const char* name) const {
        const std::filesystem::path folder{COIL_TEXT_FREETYPE_TEST_DATA};
        const Expected<FontId> font = engine->loadFontFile(folder / name);
        EXPECT_TRUE(font.has_value()) << name;
        return font.value_or(FontId{});
    }

    [[nodiscard]] ShapedRun shape(std::string_view text, float size = 10.0F) const {
        Expected<ShapedRun> run = engine->shape(inter, size, text);
        EXPECT_TRUE(run.has_value());
        return std::move(run).value_or(ShapedRun{});
    }

    /// The font of each glyph of `text`.
    [[nodiscard]] std::vector<FontId> fontsOf(std::string_view text) const {
        const ShapedRun run = shape(text);
        std::vector<FontId> fonts;
        std::ranges::transform(
            run.glyphs, std::back_inserter(fonts),
            [&run](const ShapedGlyph& glyph) { return coil::render::fontOf(run, glyph); });
        return fonts;
    }

    /// The only glyph of `text`, `pixels` per em.
    [[nodiscard]] GlyphBitmap draw(std::string_view text, float pixels) const {
        const ShapedRun run = shape(text);
        if (run.glyphs.size() != 1) {
            ADD_FAILURE() << run.glyphs.size() << " glyphs";
            return {};
        }
        const ShapedGlyph& glyph = run.glyphs.front();
        return engine->rasterize(coil::render::fontOf(run, glyph), glyph.glyph, pixels)
            .value_or(GlyphBitmap{});
    }

    std::unique_ptr<FreeTypeTextEngine> engine;
    FontId inter;
    FontId boxes;
    FontId layers;
    FontId pictures;
};

std::string join(std::initializer_list<std::string_view> parts) {
    std::string text;
    for (const std::string_view part : parts) {
        text += part;
    }
    return text;
}

TEST(FontFallback, EachCharacterIsFromTheFirstFontThatHasIt) {
    const Fonts fonts;
    const ShapedRun run = fonts.shape(join({"A", kHan, kGrin, "B"}));
    ASSERT_EQ(run.glyphs.size(), 4U);
    EXPECT_EQ(fonts.fontsOf(join({"A", kHan, kGrin, "B"})),
              (std::vector{fonts.inter, fonts.boxes, fonts.pictures, fonts.inter}));
    const float a = run.glyphs.front().advance;
    EXPECT_FLOAT_EQ(run.glyphs.at(1).position.x, a);
    EXPECT_FLOAT_EQ(run.glyphs.at(1).advance, 10.0F) << "by its own units per em";
    EXPECT_FLOAT_EQ(run.glyphs.at(2).position.x, a + 10.0F);
    EXPECT_FLOAT_EQ(run.glyphs.at(3).position.x, a + 20.0F);
    EXPECT_FLOAT_EQ(run.advance, a + 20.0F + run.glyphs.back().advance);
    EXPECT_EQ(run.glyphs.at(1).cluster, 1U);
    EXPECT_EQ(run.glyphs.at(2).cluster, 4U);
    EXPECT_EQ(run.glyphs.at(3).cluster, 8U);
}

TEST(FontFallback, WhatNobodyHasIsTheTextFontsMissingGlyph) {
    const Fonts fonts;
    const ShapedRun run = fonts.shape(join({kHan, kNobodys, "A"}));
    ASSERT_EQ(run.glyphs.size(), 3U);
    EXPECT_EQ(run.glyphs.at(1).glyph.value, 0U);
    EXPECT_EQ(run.glyphs.at(1).font, FontId{});
    EXPECT_EQ(run.glyphs.at(1).cluster, 3U);
    EXPECT_NE(run.glyphs.at(2).glyph.value, 0U);
}

TEST(FontFallback, ASymbolIsAnEmojiOnlyIfItAsksToBe) {
    const Fonts fonts;
    EXPECT_EQ(fonts.fontsOf(kUmbrella).front(), fonts.boxes);
    EXPECT_EQ(fonts.fontsOf(join({kUmbrella, kEmojiForm})).front(), fonts.pictures);
}

TEST(FontFallback, LayersOfColorsAreDrawnInTheirColors) {
    const Fonts fonts;
    const GlyphBitmap face = fonts.draw(kFace, 8.0F);
    EXPECT_EQ(face.width, 4U);
    EXPECT_EQ(face.height, 4U);
    EXPECT_EQ(face.top, 4);
    EXPECT_TRUE(face.coverage.empty());
    EXPECT_EQ(face.colors, std::vector(16, Pixel{.r = 255, .g = 0, .b = 0, .a = 255}));
    EXPECT_TRUE(fonts.draw(kHan, 8.0F).colors.empty()) << "no colours of its own";
}

/// The picture in pictures.ttf, whose bytes are not read here.
Expected<Image> fakeDecode(std::span<const std::byte> bytes) {
    EXPECT_FALSE(bytes.empty());
    Image image{2, 2};
    std::ranges::copy(std::vector<Pixel>{{.r = 255, .g = 0, .b = 0, .a = 255},
                                         {.r = 0, .g = 255, .b = 0, .a = 255},
                                         {.r = 0, .g = 0, .b = 255, .a = 255},
                                         {.r = 255, .g = 255, .b = 255, .a = 0}},
                      image.pixels().begin());
    return image;
}

TEST(FontFallback, PicturesAreResizedToTheText) {
    const Fonts fonts;
    EXPECT_TRUE(fonts.draw(kGrin, 2.0F).colors.empty()) << "nothing reads them yet";
    fonts.engine->setPngDecoder(fakeDecode);
    // The picture has 2 pixels per em.
    const GlyphBitmap same = fonts.draw(kGrin, 2.0F);
    EXPECT_EQ(same.width, 2U);
    ASSERT_EQ(same.colors.size(), 4U);
    EXPECT_EQ(same.colors.at(1), (Pixel{.r = 0, .g = 255, .b = 0, .a = 255}));

    const GlyphBitmap twice = fonts.draw(kGrin, 4.0F);
    EXPECT_EQ(twice.top, 4);
    ASSERT_EQ(twice.colors.size(), 16U);
    EXPECT_EQ(twice.colors.front(), (Pixel{.r = 255, .g = 0, .b = 0, .a = 255}));
    EXPECT_EQ(twice.colors.back().a, 0);

    const GlyphBitmap half = fonts.draw(kGrin, 1.0F);
    EXPECT_EQ(half.colors, (std::vector{Pixel{.r = 85, .g = 85, .b = 85, .a = 191}}))
        << "what is transparent adds no colour";
}

TEST(FontFallback, APictureThatCannotBeReadIsAnError) {
    const Fonts fonts;
    fonts.engine->setPngDecoder([](std::span<const std::byte>) -> Expected<Image> {
        return coil::makeUnexpected(ErrorCode::InvalidArgument, "broken");
    });
    const ShapedRun run = fonts.shape(kGrin);
    const Expected<GlyphBitmap> bitmap =
        fonts.engine->rasterize(fonts.pictures, run.glyphs.front().glyph, 2.0F);
    ASSERT_FALSE(bitmap.has_value());
    EXPECT_EQ(bitmap.error().message(), "broken");
}

TEST(FontFallback, AMissingFontFileIsNotFound) {
    const Fonts fonts;
    const Expected<FontId> font = fonts.engine->loadFontFile("no/such/font.ttf");
    ASSERT_FALSE(font.has_value());
    EXPECT_EQ(font.error().code(), ErrorCode::NotFound);
}

} // namespace
