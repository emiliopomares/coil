// layoutText: where lines break, and what is cut. Each character of the fake font is 10 wide and 20
// high.
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_layout.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::render::FontId;
using coil::render::layoutText;
using coil::render::TextFlow;
using coil::render::TextLayout;
using coil::render::testing::FakeTextEngine;

using Lines = std::vector<std::string>;

constexpr float kSize = 20.0F;
constexpr std::uint32_t kEllipsis = 0x2026;

/// The text of each line, with "~" for an ellipsis.
Lines linesOf(const TextLayout& layout) {
    Lines lines;
    for (const auto& line : layout.lines) {
        std::string text;
        for (const auto& glyph : line.run.glyphs) {
            text += glyph.glyph.value == kEllipsis ? '~' : static_cast<char>(glyph.glyph.value);
        }
        lines.push_back(text);
    }
    return lines;
}

/// `text` in lines of `characters` at most.
Lines laidOut(std::string_view text, TextFlow flow, float characters, std::size_t maxLines = 0) {
    FakeTextEngine engine;
    const Expected<TextLayout> layout =
        layoutText(engine, engine.addFont({}), kSize, text,
                   {.flow = flow, .maxWidth = characters * 10.0F, .maxLines = maxLines});
    return layout ? linesOf(*layout) : Lines{"failed"};
}

TEST(TextLayout, BreaksAtLineBreaksWhateverTheWidth) {
    EXPECT_EQ(laidOut("one\n\ntwo", TextFlow::Overflow, 1), (Lines{"one", "", "two"}));
    EXPECT_EQ(laidOut("", TextFlow::Wrap, 5), Lines{""});
    EXPECT_EQ(laidOut("a\n", TextFlow::Wrap, 5), (Lines{"a", ""}));
}

TEST(TextLayout, WrapsAfterSpacesHyphensAndSlashes) {
    EXPECT_EQ(laidOut("the quick brown fox", TextFlow::Wrap, 10),
              (Lines{"the quick", "brown fox"}));
    EXPECT_EQ(laidOut("the quick brown", TextFlow::Wrap, 9), (Lines{"the quick", "brown"}))
        << "the space after a line takes no room";
    EXPECT_EQ(laidOut("the quick   brown", TextFlow::Wrap, 9), (Lines{"the quick", "brown"}));
    EXPECT_EQ(laidOut("well-known", TextFlow::Wrap, 6), (Lines{"well-", "known"}));
    EXPECT_EQ(laidOut("/usr/lib/x", TextFlow::Wrap, 7), (Lines{"/usr/", "lib/x"}));
    EXPECT_EQ(laidOut("ab cd", TextFlow::Wrap, 5), Lines{"ab cd"});
    EXPECT_EQ(laidOut("ab cd\nef gh", TextFlow::Wrap, 3), (Lines{"ab", "cd", "ef", "gh"}));
}

/// Where each line of `text` starts, in lines of `characters` at most.
std::vector<std::size_t> startsOf(std::string_view text, float characters) {
    FakeTextEngine engine;
    const Expected<TextLayout> layout =
        layoutText(engine, engine.addFont({}), kSize, text,
                   {.flow = TextFlow::Wrap, .maxWidth = characters * 10.0F});
    return layout ? layout->starts : std::vector<std::size_t>{};
}

TEST(TextLayout, TellsWhereEachLineStarts) {
    EXPECT_EQ(startsOf("one\n\ntwo", 9), (std::vector<std::size_t>{0, 4, 5}));
    EXPECT_EQ(startsOf("ab cd\nef gh", 3), (std::vector<std::size_t>{0, 3, 6, 9}));
    EXPECT_EQ(startsOf("the quick   brown", 9), (std::vector<std::size_t>{0, 12}))
        << "the spaces belong to the line they end";
    EXPECT_EQ(startsOf("abcdefg", 3), (std::vector<std::size_t>{0, 3, 6}));
    EXPECT_EQ(startsOf("", 3), std::vector<std::size_t>{0});
}

TEST(TextLayout, BreaksAWordThatIsWiderThanALine) {
    EXPECT_EQ(laidOut("a abcdefg h", TextFlow::Wrap, 3), (Lines{"a", "abc", "def", "g h"}));
    EXPECT_EQ(laidOut("abc", TextFlow::Wrap, 0), (Lines{"a", "b", "c"})) << "one at least";
    EXPECT_EQ(laidOut("  abcd", TextFlow::Wrap, 4), (Lines{"  ab", "cd"}));
}

TEST(TextLayout, CutsWithAnEllipsis) {
    EXPECT_EQ(laidOut("abcdef", TextFlow::Ellipsis, 6), Lines{"abcdef"});
    EXPECT_EQ(laidOut("abcdef", TextFlow::Ellipsis, 5), Lines{"abcd~"});
    EXPECT_EQ(laidOut("ab cdef", TextFlow::Ellipsis, 4), Lines{"ab~"}) << "no space before it";
    EXPECT_EQ(laidOut("abc", TextFlow::Ellipsis, 0), Lines{"~"});
    EXPECT_EQ(laidOut("abcdef\nx", TextFlow::Ellipsis, 3), (Lines{"ab~", "x"}));
}

TEST(TextLayout, TheLastLineAllowedSaysThatThereIsMore) {
    EXPECT_EQ(laidOut("aa bb cc dd", TextFlow::Wrap, 5, 2), (Lines{"aa bb", "cc dd"}));
    EXPECT_EQ(laidOut("aa bb cc dd ee", TextFlow::Wrap, 5, 2), (Lines{"aa bb", "cc d~"}));
    EXPECT_EQ(laidOut("aa\nbb", TextFlow::Overflow, 5, 1), Lines{"aa~"});
    EXPECT_EQ(laidOut("aa\nbb\ncc", TextFlow::Wrap, 5, 2), (Lines{"aa", "bb~"}));
}

TEST(TextLayout, NeverSplitsACharacter) {
    FakeTextEngine engine;
    const Expected<TextLayout> layout =
        layoutText(engine, engine.addFont({}), kSize, "\xC3\xB1\xC3\xB1\xC3\xB1",
                   {.flow = TextFlow::Wrap, .maxWidth = 20.0F});
    ASSERT_TRUE(layout.has_value());
    EXPECT_EQ(layout->lines.size(), 2U);
    EXPECT_EQ(layout->size, (Size{.width = 20.0F, .height = 40.0F}));
}

TEST(TextLayout, FailsAsMeasuringDoes) {
    FakeTextEngine engine;
    const FontId font = engine.addFont({});
    EXPECT_FALSE(layoutText(engine, {}, kSize, "a").has_value());
    EXPECT_FALSE(layoutText(engine, font, 0.0F, "a").has_value());
    EXPECT_FALSE(layoutText(engine, font, kSize, "a\n\xFF").has_value());
}

TEST(TextLayout, DrawsEachLineWhereItsAlignmentPutsIt) {
    FakeTextEngine engine;
    const Expected<TextLayout> layout = layoutText(engine, engine.addFont({}), kSize, "abcd\nab");
    ASSERT_TRUE(layout.has_value());
    coil::render::DrawList list;
    coil::render::Painter painter{list};
    coil::render::drawText(
        painter, {.origin = {.x = 100.0F, .y = 50.0F}, .size = {.width = 60.0F, .height = 40.0F}},
        *layout, {}, 0.5F);
    std::vector<Point> origins;
    for (const auto& command : list.commands()) {
        if (const auto* run = std::get_if<coil::render::DrawGlyphRun>(&command)) {
            origins.push_back(run->origin);
        }
    }
    const float baseline = layout->lines.front().baseline;
    EXPECT_EQ(origins, (std::vector<Point>{{.x = 110.0F, .y = 50.0F + baseline},
                                           {.x = 120.0F, .y = 70.0F + baseline}}));
}

} // namespace
