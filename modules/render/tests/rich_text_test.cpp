// layoutRichText and drawRichText. A character of the fake font is half its size wide, and its
// line is as high as its size, four fifths of it above the baseline.
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/rich_text.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::FontId;
using coil::render::layoutRichText;
using coil::render::RichTextLayout;
using coil::render::TextSpan;
using coil::render::testing::FakeTextEngine;

const Color kRed = Color::fromHex(0xFF0000FFU);
const Color kBlue = Color::fromHex(0x0000FFFFU);

struct Fixture {
    FakeTextEngine engine;
    FontId font = engine.addFont({});

    [[nodiscard]] TextSpan span(std::string text, float size = 20.0F, Color color = kRed) const {
        return TextSpan{.text = std::move(text), .font = font, .size = size, .color = color};
    }

    [[nodiscard]] RichTextLayout laidOut(const std::vector<TextSpan>& spans,
                                         float maxWidth = 1000.0F) const {
        const Expected<RichTextLayout> layout = layoutRichText(engine, spans, maxWidth);
        EXPECT_TRUE(layout.has_value());
        return layout.value_or(RichTextLayout{});
    }
};

/// The x and span of each run of `line` of `layout`.
std::vector<std::pair<float, std::size_t>> runsOf(const RichTextLayout& layout, std::size_t line) {
    std::vector<std::pair<float, std::size_t>> runs;
    for (const auto& run : layout.lines.at(line).runs) {
        runs.emplace_back(run.x, run.span);
    }
    return runs;
}

TEST(RichText, SpansFollowOneAnotherInTheirOwnColours) {
    const Fixture f;
    const RichTextLayout layout = f.laidOut({f.span("ab "), f.span("cd", 20.0F, kBlue)});
    ASSERT_EQ(layout.lines.size(), 1U);
    EXPECT_EQ(runsOf(layout, 0),
              (std::vector<std::pair<float, std::size_t>>{{0.0F, 0}, {30.0F, 1}}));
    EXPECT_EQ(layout.lines.front().runs.back().color, kBlue);
    EXPECT_EQ(layout.size, (Size{.width = 50.0F, .height = 20.0F}));
}

TEST(RichText, SizesShareTheBaselineOfTheirLine) {
    const Fixture f;
    const RichTextLayout layout = f.laidOut({f.span("a"), f.span("B", 40.0F)});
    ASSERT_EQ(layout.lines.size(), 1U);
    EXPECT_EQ(layout.lines.front().baseline, 32.0F);
    EXPECT_EQ(layout.lines.front().size, (Size{.width = 30.0F, .height = 40.0F}));
}

TEST(RichText, WrapsBetweenWordsEvenWhereASpanEndsInOne) {
    const Fixture f;
    const RichTextLayout layout =
        f.laidOut({f.span("one two "), f.span("three", 20.0F, kBlue)}, 80.0F);
    ASSERT_EQ(layout.lines.size(), 2U);
    EXPECT_EQ(layout.lines.front().size.width, 70.0F) << "the space at its end does not count";
    EXPECT_EQ(runsOf(layout, 1), (std::vector<std::pair<float, std::size_t>>{{0.0F, 1}}));

    const RichTextLayout split = f.laidOut({f.span("ab"), f.span("cd ef", 20.0F, kBlue)}, 30.0F);
    ASSERT_EQ(split.lines.size(), 2U);
    EXPECT_EQ(runsOf(split, 0), (std::vector<std::pair<float, std::size_t>>{{0.0F, 0}, {20.0F, 1}}))
        << "\"abcd\" is one word, too wide for a line, and stays whole";
    EXPECT_EQ(split.lines.front().size.width, 40.0F);
}

TEST(RichText, LineBreaksMakeLinesEvenEmptyOnes) {
    const Fixture f;
    EXPECT_EQ(f.laidOut({f.span("a\n\nb")}).lines.size(), 3U);
    const RichTextLayout ending = f.laidOut({f.span("a\n", 40.0F)});
    ASSERT_EQ(ending.lines.size(), 2U);
    EXPECT_EQ(ending.lines.back().size.height, 40.0F) << "as high as the text before it";
    EXPECT_EQ(f.laidOut({}).lines.size(), 1U);
}

TEST(RichText, TheWordsOfASpanOnALineAreOneRun) {
    const Fixture f;
    const RichTextLayout layout = f.laidOut({f.span("ab cd ef"), f.span("g")}, 50.0F);
    ASSERT_EQ(layout.lines.size(), 2U);
    ASSERT_EQ(layout.lines.front().runs.size(), 1U);
    const coil::render::ShapedRun& run = layout.lines.front().runs.front().run;
    ASSERT_EQ(run.glyphs.size(), 6U) << "\"ab cd \"";
    EXPECT_EQ(run.glyphs.back().position.x, 50.0F);
    EXPECT_EQ(run.glyphs.back().cluster, 5U) << "counted in the span's text";
    EXPECT_EQ(run.advance, 60.0F);
    EXPECT_EQ(runsOf(layout, 1),
              (std::vector<std::pair<float, std::size_t>>{{0.0F, 0}, {20.0F, 1}}));
}

TEST(RichText, FailsAsMeasuringDoes) {
    const Fixture f;
    const std::vector<TextSpan> spans{
        TextSpan{.text = "a", .font = FontId{.value = 99}, .size = 20.0F, .color = kRed}};
    EXPECT_FALSE(layoutRichText(f.engine, spans).has_value());
}

TEST(RichText, DrawsEachRunAtItsPlaceInItsColour) {
    const Fixture f;
    const RichTextLayout layout = f.laidOut({f.span("ab "), f.span("cd", 20.0F, kBlue)});
    DrawList list;
    coil::render::Painter painter{list};
    coil::render::drawRichText(
        painter, Rect{.origin = {.x = 5.0F, .y = 7.0F}, .size = {.width = 150.0F, .height = 20.0F}},
        layout, 1.0F);
    std::vector<std::pair<Point, Color>> drawn;
    for (const auto& command : list.commands()) {
        if (const auto* glyphs = std::get_if<coil::render::DrawGlyphRun>(&command)) {
            drawn.emplace_back(glyphs->origin, glyphs->color);
        }
    }
    EXPECT_EQ(drawn, (std::vector<std::pair<Point, Color>>{{{.x = 105.0F, .y = 23.0F}, kRed},
                                                           {{.x = 135.0F, .y = 23.0F}, kBlue}}));
}

} // namespace
