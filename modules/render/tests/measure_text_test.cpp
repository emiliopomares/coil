// SPEC-0034: text measurement for layout.
#include <coil/foundation/error.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>

#include <gtest/gtest.h>

#include <format>
#include <limits>
#include <string_view>

namespace {

using coil::ErrorCode;
using coil::Expected;
using coil::render::FontId;
using coil::render::MeasuredText;
using coil::render::measureText;
using coil::render::ShapedRun;
using coil::render::testing::FakeFontDesc;
using coil::render::testing::FakeTextEngine;

/// 5 DIPs per glyph at size 10; line height 8 + 2 + 1 = 11; baseline 0.5 + 8 = 8.5.
constexpr FakeFontDesc kFont{.advance = 0.5F, .ascent = 0.8F, .descent = 0.2F, .lineGap = 0.1F};

/// The measurement, or an empty one (and a test failure) if it fails.
MeasuredText measured(const FakeTextEngine& engine, FontId font, float size,
                      std::string_view text) {
    const Expected<MeasuredText> result = measureText(engine, font, size, text);
    EXPECT_TRUE(result.has_value())
        << "measureText failed: " << (result ? "" : std::format("{}", result.error()));
    return result.value_or(MeasuredText{});
}

/// `result` failed with `code`.
::testing::AssertionResult failsWith(const Expected<MeasuredText>& result, ErrorCode code) {
    if (result.has_value()) {
        return ::testing::AssertionFailure() << "succeeded, expected " << std::format("{}", code);
    }
    if (result.error().code() != code) {
        return ::testing::AssertionFailure() << "failed with " << std::format("{}", result.error())
                                             << ", expected " << std::format("{}", code);
    }
    return ::testing::AssertionSuccess();
}

TEST(MeasureText, AC1_SizeBaselineAndRun) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    const MeasuredText text = measured(engine, font, 10.0F, "Hello");
    EXPECT_FLOAT_EQ(text.size.width, 25.0F);
    EXPECT_FLOAT_EQ(text.size.height, 11.0F);
    EXPECT_FLOAT_EQ(text.baseline, 8.5F);
    const Expected<ShapedRun> run = engine.shape(font, 10.0F, "Hello");
    ASSERT_TRUE(run.has_value());
    EXPECT_EQ(text.run, *run);
}

TEST(MeasureText, AC2_EmptyTextKeepsLineHeight) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    const MeasuredText text = measured(engine, font, 10.0F, "");
    EXPECT_FLOAT_EQ(text.size.width, 0.0F);
    EXPECT_FLOAT_EQ(text.size.height, 11.0F);
    EXPECT_FLOAT_EQ(text.baseline, 8.5F);
    EXPECT_TRUE(text.run.glyphs.empty());
}

TEST(MeasureText, AC3_LinearInSize) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    const MeasuredText small = measured(engine, font, 10.0F, "Hello");
    const MeasuredText large = measured(engine, font, 20.0F, "Hello");
    // Control: a real measurement, so two empty results can't pass.
    ASSERT_FLOAT_EQ(small.size.width, 25.0F);
    EXPECT_FLOAT_EQ(large.size.width, 2.0F * small.size.width);
    EXPECT_FLOAT_EQ(large.size.height, 2.0F * small.size.height);
    EXPECT_FLOAT_EQ(large.baseline, 2.0F * small.baseline);
}

TEST(MeasureText, AC4_ShaperErrorsPropagate) {
    FakeTextEngine engine;
    const FontId font = engine.addFont(kFont);
    EXPECT_TRUE(failsWith(measureText(engine, FontId{999}, 10.0F, "Hello"), ErrorCode::NotFound));
    EXPECT_TRUE(failsWith(measureText(engine, font, 0.0F, "Hello"), ErrorCode::InvalidArgument));
    EXPECT_TRUE(
        failsWith(measureText(engine, font, std::numeric_limits<float>::quiet_NaN(), "Hello"),
                  ErrorCode::InvalidArgument));
    EXPECT_TRUE(failsWith(measureText(engine, font, 10.0F, "\xFF"), ErrorCode::InvalidArgument));
}

} // namespace
