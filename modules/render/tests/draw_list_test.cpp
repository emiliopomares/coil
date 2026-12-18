#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/text.hpp>

#include <gtest/gtest.h>

#include <ostream>

namespace coil::render {
inline namespace {

// Readable failure messages (test-only; GoogleTest uses operator<<).
std::ostream& operator<<(std::ostream& os, const DrawList& list) {
    return os << "DrawList{" << list.commands().size() << " commands}";
}

} // namespace
} // namespace coil::render

namespace {

using coil::foundation::Rect;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::PopClip;

TEST(DrawList, AC8_IsPlainComparableData) {
    DrawList list;
    EXPECT_TRUE(list.empty());
    EXPECT_EQ(list, DrawList{});

    const FillRect fill{
        .rect = Rect{.origin = {.x = 1.0F, .y = 2.0F}, .size = {.width = 3.0F, .height = 4.0F}},
        .paint = Color{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F}};
    list.append(fill);
    EXPECT_FALSE(list.empty());
    ASSERT_EQ(list.commands().size(), 1U);
    EXPECT_NE(list, DrawList{});

    const DrawList copy = list;
    EXPECT_EQ(copy, list);
    list.append(PopClip{});
    EXPECT_NE(copy, list);
    EXPECT_EQ(copy.commands().size(), 1U);

    list.clear();
    EXPECT_TRUE(list.empty());
    EXPECT_EQ(list, DrawList{});
}

TEST(DrawList, ScalesWhatWasRecordedSeenFromAPoint) {
    using coil::render::DrawGlyphRun;
    const auto text = [](float x, float y, float size, float second) {
        return DrawGlyphRun{.origin = {.x = x, .y = y},
                            .run = {.font = coil::render::FontId{1},
                                    .size = size,
                                    .glyphs = {{.glyph = coil::render::GlyphId{7}, .position = {}},
                                               {.glyph = coil::render::GlyphId{8},
                                                .position = {.x = second, .y = 0.0F}}},
                                    .advance = 2.0F * second},
                            .color = {}};
    };
    DrawList list;
    list.append(text(4.0F, 5.0F, 10.0F, 6.0F));
    list.append(text(4.0F, 5.0F, 10.0F, 6.0F));
    list.scale(1, 3.0F, {.x = 1.0F, .y = 1.0F});
    DrawList expected;
    expected.append(text(4.0F, 5.0F, 10.0F, 6.0F));
    expected.append(text(10.0F, 13.0F, 30.0F, 18.0F));
    EXPECT_EQ(list, expected);
}

TEST(DrawList, MovesWhatWasRecorded) {
    using coil::render::FillRect;
    using coil::render::LinearGradient;
    const auto fill = [](float x, float y) {
        return FillRect{
            .rect = {.origin = {.x = x, .y = y}, .size = {.width = 2.0F, .height = 3.0F}},
            .paint = LinearGradient{
                .start = {.x = x, .y = y}, .end = {.x = x + 2.0F, .y = y}, .stops = {}}};
    };
    DrawList list;
    list.append(fill(1.0F, 1.0F));
    list.append(fill(1.0F, 1.0F));
    list.translate(1, {.x = -1.0F, .y = 10.0F});
    DrawList expected;
    expected.append(fill(1.0F, 1.0F));
    expected.append(fill(0.0F, 11.0F));
    EXPECT_EQ(list, expected);
}

} // namespace
