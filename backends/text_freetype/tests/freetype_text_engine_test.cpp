#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_contract.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::render {

namespace {

/// A new engine; a failure to create one is a broken test environment.
std::unique_ptr<text_freetype::FreeTypeTextEngine> newEngine() {
    Expected<std::unique_ptr<text_freetype::FreeTypeTextEngine>> engine =
        text_freetype::createFreeTypeTextEngine();
    COIL_EXPECTS(engine.has_value());
    return std::move(*engine);
}

} // namespace

template <>
struct TextContractTraits<text_freetype::FreeTypeTextEngine> {
    static std::unique_ptr<text_freetype::FreeTypeTextEngine> make() { return newEngine(); }

    static FontId addFont(text_freetype::FreeTypeTextEngine& engine) {
        const Expected<FontId> font = engine.loadFont(text_freetype::defaultFontData());
        EXPECT_TRUE(font.has_value()) << "the default font did not load";
        return font.value_or(FontId{});
    }
};

using FreeTypeImplementations = ::testing::Types<text_freetype::FreeTypeTextEngine>;
INSTANTIATE_TYPED_TEST_SUITE_P(FreeType, TextContract, FreeTypeImplementations);

namespace {

using text_contract_detail::bytesOf;
using text_contract_detail::failsWith;
using text_contract_detail::succeeds;
using text_freetype::defaultFontData;
using text_freetype::defaultFontLicense;
using text_freetype::FreeTypeTextEngine;

// Inter Regular 4.1, read with fontTools:
//   python3 -c "from fontTools.ttLib import TTFont; f = TTFont('fonts/Inter-Regular.ttf');
//     o = f['OS/2']; print(f['head'].unitsPerEm, o.sTypoAscender, o.sTypoDescender,
//     o.sTypoLineGap, o.sCapHeight)"
//   -> 2048 1984 -494 0 1490
// The font sets USE_TYPO_METRICS, and its hhea table has the same three values.
constexpr float kUnitsPerEm = 2048.0F;
constexpr float kAscender = 1984.0F;
constexpr float kDescender = 494.0F; // -494, reported positive
constexpr float kLineGap = 0.0F;
constexpr float kCapHeight = 1490.0F;

/// Loads the default font; FontId{} (and a test failure) if it fails.
FontId loadDefault(FreeTypeTextEngine& engine) {
    const Expected<FontId> font = engine.loadFont(defaultFontData());
    EXPECT_TRUE(succeeds(font));
    return font.value_or(FontId{});
}

/// The glyphs of `text` at `size`; empty (and a test failure) if shaping fails.
std::vector<ShapedGlyph> glyphsOf(const FreeTypeTextEngine& engine, FontId font, float size,
                                  std::string_view text) {
    Expected<ShapedRun> run = engine.shape(font, size, text);
    EXPECT_TRUE(succeeds(run));
    return run.has_value() ? std::move(run->glyphs) : std::vector<ShapedGlyph>{};
}

/// The advance of `text` at 16; 0 (and a test failure) if shaping fails.
float advanceOf(const FreeTypeTextEngine& engine, FontId font, std::string_view text) {
    const Expected<ShapedRun> run = engine.shape(font, 16.0F, text);
    EXPECT_TRUE(succeeds(run));
    return run.has_value() ? run->advance : 0.0F;
}

/// The bitmap of `glyph` at `pixelSize`; an empty one (and a test failure) if it fails.
GlyphBitmap bitmapOf(const FreeTypeTextEngine& engine, FontId font, GlyphId glyph,
                     float pixelSize) {
    Expected<GlyphBitmap> bitmap = engine.rasterize(font, glyph, pixelSize);
    EXPECT_TRUE(succeeds(bitmap));
    return bitmap.has_value() ? std::move(*bitmap) : GlyphBitmap{};
}

TEST(FreeTypeTextEngine, AC2_DefaultFontLoadsWithItsMetrics) {
    const std::span<const std::byte> data = defaultFontData();
    EXPECT_FALSE(data.empty());
    EXPECT_EQ(defaultFontData().data(), data.data()) << "a different span on each call";
    EXPECT_EQ(defaultFontData().size(), data.size());

    const auto engine = newEngine();
    const FontId first = loadDefault(*engine);
    const FontId second = loadDefault(*engine);
    EXPECT_NE(first.value, 0U);
    EXPECT_NE(first, second);

    const Expected<FontMetrics> metrics = engine->metrics(first, 16.0F);
    ASSERT_TRUE(succeeds(metrics));
    EXPECT_NEAR(metrics->ascent, kAscender * 16.0F / kUnitsPerEm, 1e-4);
    EXPECT_NEAR(metrics->descent, kDescender * 16.0F / kUnitsPerEm, 1e-4);
    EXPECT_NEAR(metrics->lineGap, kLineGap * 16.0F / kUnitsPerEm, 1e-4);

    const std::string_view license = defaultFontLicense();
    EXPECT_NE(license.find("SIL Open Font License"), std::string_view::npos);
    EXPECT_NE(license.find("Copyright (c) 2016 The Inter Project Authors"), std::string_view::npos);
}

TEST(FreeTypeTextEngine, AC3_ShapingUsesTheFont) {
    const auto engine = newEngine();
    const FontId font = loadDefault(*engine);

    const float pair = advanceOf(*engine, font, "AV");
    const float a = advanceOf(*engine, font, "A");
    const float v = advanceOf(*engine, font, "V");
    EXPECT_GT(a, 0.0F);
    EXPECT_GT(v, 0.0F);
    EXPECT_LT(pair, a + v) << "\"AV\" is not kerned";

    const std::vector<ShapedGlyph> hello = glyphsOf(*engine, font, 16.0F, "Hello");
    ASSERT_EQ(hello.size(), 5U);
    for (const ShapedGlyph& glyph : hello) {
        EXPECT_NE(glyph.glyph.value, 0U) << "a letter of \"Hello\" is .notdef";
    }
    EXPECT_EQ(hello.at(2).glyph, hello.at(3).glyph) << "the two l's differ";

    // "日" (U+65E5): Inter has no CJK glyphs.
    const std::vector<ShapedGlyph> missing = glyphsOf(*engine, font, 16.0F, "\xE6\x97\xA5");
    ASSERT_EQ(missing.size(), 1U);
    EXPECT_EQ(missing.front().glyph, GlyphId{0});
}

TEST(FreeTypeTextEngine, AC4_GlyphsRasterizeAntiAliasedAtScale) {
    const auto engine = newEngine();
    const FontId font = loadDefault(*engine);
    const std::vector<ShapedGlyph> shaped = glyphsOf(*engine, font, 16.0F, "H");
    ASSERT_EQ(shaped.size(), 1U);
    const GlyphId h = shaped.front().glyph;

    const GlyphBitmap small = bitmapOf(*engine, font, h, 16.0F);
    const GlyphBitmap large = bitmapOf(*engine, font, h, 32.0F);
    ASSERT_GT(small.height, 0U);
    EXPECT_LE(std::abs(static_cast<int>(large.height) - (2 * static_cast<int>(small.height))), 2);
    for (const auto& [bitmap, pixels] : {std::pair{&small, 16.0F}, std::pair{&large, 32.0F}}) {
        const auto expectedTop =
            static_cast<std::int32_t>(std::ceil(kCapHeight * pixels / kUnitsPerEm));
        EXPECT_LE(std::abs(bitmap->top - expectedTop), 1) << "at " << pixels << " px";
    }
    EXPECT_TRUE(std::ranges::any_of(large.coverage, [](std::uint8_t c) { return c >= 250U; }))
        << "no fully covered pixel";
    EXPECT_TRUE(std::ranges::any_of(large.coverage, [](std::uint8_t c) {
        return c > 0U && c < 255U;
    })) << "not anti-aliased";
}

TEST(FreeTypeTextEngine, AC5_TruncatedFontDataFails) {
    const auto engine = newEngine();
    const std::span<const std::byte> data = defaultFontData();
    ASSERT_GE(data.size(), 1024U);
    EXPECT_TRUE(failsWith(engine->loadFont(data.first(1024)), ErrorCode::InvalidArgument));
    constexpr std::string_view kTrueTypeHeader{"\x00\x01\x00\x00", 4};
    EXPECT_TRUE(failsWith(engine->loadFont(bytesOf(kTrueTypeHeader)), ErrorCode::InvalidArgument));
}

TEST(FreeTypeTextEngine, AC6_EngineKeepsItsOwnCopy) {
    const auto engine = newEngine();
    std::vector<std::byte> copy(defaultFontData().begin(), defaultFontData().end());
    ASSERT_FALSE(copy.empty());
    const Expected<FontId> fromCopy = engine->loadFont(copy);
    ASSERT_TRUE(succeeds(fromCopy));
    std::ranges::fill(copy, std::byte{0});
    const FontId reference = loadDefault(*engine);

    const std::vector<ShapedGlyph> copied = glyphsOf(*engine, *fromCopy, 16.0F, "Hello");
    const std::vector<ShapedGlyph> expected = glyphsOf(*engine, reference, 16.0F, "Hello");
    ASSERT_FALSE(expected.empty());
    EXPECT_EQ(copied, expected);
    for (const ShapedGlyph& glyph : expected) {
        EXPECT_EQ(bitmapOf(*engine, *fromCopy, glyph.glyph, 24.0F),
                  bitmapOf(*engine, reference, glyph.glyph, 24.0F))
            << "glyph " << glyph.glyph.value;
    }
}

TEST(FreeTypeTextEngine, AC7_EnginesShareNoState) {
    const auto first = newEngine();
    const auto second = newEngine();
    const FontId firstFont = loadDefault(*first);
    const FontId secondFont = loadDefault(*second);

    const std::vector<ShapedGlyph> one = glyphsOf(*first, firstFont, 16.0F, "Hello, world");
    const std::vector<ShapedGlyph> two = glyphsOf(*second, secondFont, 16.0F, "Hello, world");
    ASSERT_FALSE(one.empty());
    EXPECT_EQ(one, two);

    const std::vector<ShapedGlyph> g = glyphsOf(*first, firstFont, 16.0F, "g");
    ASSERT_EQ(g.size(), 1U);
    const GlyphBitmap fromFirst = bitmapOf(*first, firstFont, g.front().glyph, 24.0F);
    EXPECT_GT(fromFirst.width, 0U);
    EXPECT_EQ(fromFirst, bitmapOf(*second, secondFont, g.front().glyph, 24.0F));
}

} // namespace

} // namespace coil::render
