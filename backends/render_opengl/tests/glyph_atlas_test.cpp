// The glyph atlas packs bitmaps in shelves, texel for pixel, and reports when it is full.
#include "../src/glyph_atlas.hpp"

#include <coil/foundation/error.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace {

using coil::Expected;
using coil::foundation::ErrorCode;
using coil::render::FontId;
using coil::render::GlyphBitmap;
using coil::render::GlyphId;
using coil::render::testing::FakeTextEngine;
using coil::render_opengl::detail::GlyphAtlas;
using coil::render_opengl::detail::PlacedGlyph;

/// At pixel size 10 every fake glyph is 5 x 10 (top 8) and fully covered; spaces are empty.
struct Harness {
    FakeTextEngine engine;
    FontId font = engine.addFont({});

    /// The glyph for code point `c` at pixel size 10; a test failure on error.
    std::optional<PlacedGlyph> place(GlyphAtlas& atlas, char c, float pixelSize = 10.0F) const {
        const auto placed =
            atlas.place(engine, font, GlyphId{.value = static_cast<std::uint32_t>(c)}, pixelSize);
        EXPECT_TRUE(placed.has_value());
        return placed.value_or(std::nullopt);
    }
};

TEST(GlyphAtlas, PacksGlyphsSideBySideInAShelf) {
    const Harness h;
    GlyphAtlas atlas{64};
    EXPECT_EQ(
        h.place(atlas, 'a'),
        (PlacedGlyph{.left = 0, .top = 8, .width = 5, .height = 10, .atlasX = 0, .atlasY = 0}));
    EXPECT_EQ(
        h.place(atlas, 'b'),
        (PlacedGlyph{.left = 0, .top = 8, .width = 5, .height = 10, .atlasX = 5, .atlasY = 0}));
    EXPECT_EQ(atlas.glyphCount(), 2U);
}

TEST(GlyphAtlas, ReusesAPlacedGlyphAndUploadsItOnce) {
    const Harness h;
    GlyphAtlas atlas{64};
    const auto first = h.place(atlas, 'a');
    EXPECT_EQ(h.place(atlas, 'a'), first);
    const auto uploads = atlas.takeUploads();
    ASSERT_EQ(uploads.size(), 1U);
    EXPECT_EQ(uploads.front().width, 5U);
    EXPECT_EQ(uploads.front().height, 10U);
    EXPECT_EQ(uploads.front().coverage, std::vector<std::uint8_t>(50, 255));
    EXPECT_TRUE(atlas.takeUploads().empty());
    // Another pixel size is another bitmap.
    EXPECT_NE(h.place(atlas, 'a', 20.0F), first);
}

TEST(GlyphAtlas, OpensANewShelfWhenTheRowIsFull) {
    const Harness h;
    GlyphAtlas atlas{12}; // two 5-wide glyphs per shelf, one 10-high shelf
    ASSERT_TRUE(h.place(atlas, 'a').has_value());
    ASSERT_TRUE(h.place(atlas, 'b').has_value());
    // A third glyph needs a second shelf at y = 10, which does not fit in 12 rows.
    EXPECT_EQ(h.place(atlas, 'c'), std::nullopt);

    GlyphAtlas tall{24};
    ASSERT_TRUE(h.place(tall, 'a').has_value());
    ASSERT_TRUE(h.place(tall, 'b').has_value());
    ASSERT_TRUE(h.place(tall, 'c').has_value());
    ASSERT_TRUE(h.place(tall, 'd').has_value());
    EXPECT_EQ(
        h.place(tall, 'e'),
        (PlacedGlyph{.left = 0, .top = 8, .width = 5, .height = 10, .atlasX = 0, .atlasY = 10}));
}

TEST(GlyphAtlas, ClearFreesEverything) {
    const Harness h;
    GlyphAtlas atlas{12};
    ASSERT_TRUE(h.place(atlas, 'a').has_value());
    ASSERT_TRUE(h.place(atlas, 'b').has_value());
    ASSERT_EQ(h.place(atlas, 'c'), std::nullopt);
    atlas.clear();
    EXPECT_EQ(atlas.glyphCount(), 0U);
    EXPECT_TRUE(atlas.takeUploads().empty());
    EXPECT_EQ(
        h.place(atlas, 'c'),
        (PlacedGlyph{.left = 0, .top = 8, .width = 5, .height = 10, .atlasX = 0, .atlasY = 0}));
}

TEST(GlyphAtlas, EmptyGlyphsTakeNoSpace) {
    const Harness h;
    GlyphAtlas atlas{64};
    EXPECT_EQ(h.place(atlas, ' '), (PlacedGlyph{}));
    EXPECT_TRUE(atlas.takeUploads().empty());
    EXPECT_EQ(h.place(atlas, 'a').value_or(PlacedGlyph{.atlasX = 99}).atlasX, 0U);
}

TEST(GlyphAtlas, RasterizerErrorsPassThrough) {
    const Harness h;
    GlyphAtlas atlas{64};
    const auto placed = atlas.place(h.engine, FontId{.value = 99}, GlyphId{.value = 'a'}, 10.0F);
    ASSERT_FALSE(placed.has_value());
    EXPECT_EQ(placed.error().code(), ErrorCode::NotFound);
}

/// A rasterizer whose only glyph is three pixels in a row: red, half-transparent green and nothing.
class ColorGlyph final : public coil::render::FontRasterizer {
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

TEST(GlyphAtlas, ColorsTakeATexelPerComponent) {
    const ColorGlyph glyphs;
    GlyphAtlas atlas{64};
    const auto placed = atlas.place(glyphs, FontId{.value = 1}, GlyphId{.value = 1}, 10.0F);
    ASSERT_TRUE(placed.has_value() && placed->has_value());
    EXPECT_EQ(placed->value_or(PlacedGlyph{}),
              (PlacedGlyph{.left = 1, .top = 1, .width = 3, .height = 1, .colored = true}));
    const auto uploads = atlas.takeUploads();
    ASSERT_EQ(uploads.size(), 1U);
    EXPECT_EQ(uploads.front().width, 12U);
    EXPECT_EQ(uploads.front().coverage,
              (std::vector<std::uint8_t>{255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 0, 0}));
    EXPECT_EQ(atlas.place(glyphs, FontId{.value = 1}, GlyphId{.value = 2}, 10.0F)
                  .value_or(std::nullopt)
                  .value_or(PlacedGlyph{})
                  .atlasX,
              12U);
}

} // namespace
