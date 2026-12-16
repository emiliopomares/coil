// Label: one line of shaped text, measured, aligned and automatable (EPIC-010 / EPIC-011 slice).
#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/widgets/label.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::AutomationRole;
using coil::core::UiContext;
using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::layout::BoxConstraints;
using coil::layout::layoutRoot;
using coil::platform::FrameScheduler;
using coil::platform::testing::FakeClock;
using coil::render::Color;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FontId;
using coil::render::testing::FakeTextEngine;
using coil::widgets::Label;
using coil::widgets::TextAlignment;
using coil::widgets::TextStyle;

constexpr Color kWhite = Color::fromRgba8(255, 255, 255);
constexpr Color kRed = Color::fromRgba8(255, 0, 0);

/// A context and a fake font: at size 10 every glyph is 5 wide, a line 10 tall, baseline at 8.
struct Harness {
    Harness() { font = engine.addFont({}); }

    [[nodiscard]] TextStyle style() const {
        return TextStyle{.font = font, .size = 10.0F, .color = kWhite};
    }

    /// A label showing `text`, failing the test on error.
    std::unique_ptr<Label> make(std::string text) {
        Expected<std::unique_ptr<Label>> label =
            Label::create(context, engine, style(), std::move(text));
        EXPECT_TRUE(label.has_value()) << "Label::create failed";
        return label ? std::move(*label) : nullptr;
    }

    UiContext context;
    FakeTextEngine engine;
    FontId font;
};

/// The only glyph run `label` draws, laid out at `size` (a default run, failing the test, if it
/// draws none or several).
DrawGlyphRun drawnRun(Label& label, Size size) {
    EXPECT_TRUE(layoutRoot(label, size).has_value());
    DrawList list;
    label.paintTree(list);
    std::vector<DrawGlyphRun> runs;
    for (const auto& command : list.commands()) {
        if (const auto* run = std::get_if<DrawGlyphRun>(&command)) {
            runs.push_back(*run);
        }
    }
    EXPECT_EQ(runs.size(), 1U);
    return runs.size() == 1 ? runs.front() : DrawGlyphRun{};
}

/// Where `alignment` puts "Hi" (10 x 10) in a 100 x 30 area: vertically centred, so the top is
/// (30 - 10) / 2 = 10 and the baseline 18.
Point originFor(TextAlignment alignment) {
    Harness h;
    const std::unique_ptr<Label> label = h.make("Hi");
    if (label == nullptr) {
        return {};
    }
    label->setAlignment(alignment);
    const DrawGlyphRun run = drawnRun(*label, Size{.width = 100.0F, .height = 30.0F});
    EXPECT_EQ(run.color, kWhite);
    EXPECT_EQ(run.run.glyphs.size(), 2U);
    return run.origin;
}

TEST(Label, MeasuresAsItsLine) {
    Harness h;
    const std::unique_ptr<Label> label = h.make("Hi");
    ASSERT_NE(label, nullptr);
    EXPECT_EQ(label->measure(BoxConstraints::unbounded()), (Size{.width = 10.0F, .height = 10.0F}));

    // Constrained like any element.
    const Expected<BoxConstraints> narrow = BoxConstraints::create(0.0F, 6.0F, 0.0F, 100.0F);
    ASSERT_TRUE(narrow.has_value());
    EXPECT_EQ(label->measure(*narrow), (Size{.width = 6.0F, .height = 10.0F}));
}

TEST(Label, AlignsItsLine) {
    EXPECT_EQ(originFor(TextAlignment::Start), (Point{.x = 0.0F, .y = 18.0F}));
    EXPECT_EQ(originFor(TextAlignment::Center), (Point{.x = 45.0F, .y = 18.0F}));
    EXPECT_EQ(originFor(TextAlignment::End), (Point{.x = 90.0F, .y = 18.0F}));
}

TEST(Label, SetTextReshapesAndInvalidates) {
    Harness h;
    FakeClock clock;
    FrameScheduler scheduler{clock, std::chrono::milliseconds{16}};
    h.context.setFrameScheduler(&scheduler);
    scheduler.frameRendered();
    ASSERT_TRUE(clock.advance(std::chrono::milliseconds{16}).has_value());

    const std::unique_ptr<Label> label = h.make("Hi");
    ASSERT_NE(label, nullptr);
    ASSERT_FALSE(scheduler.frameDue());

    ASSERT_TRUE(label->setText("Hello").has_value());
    EXPECT_EQ(label->text(), "Hello");
    EXPECT_EQ(label->measure(BoxConstraints::unbounded()), (Size{.width = 25.0F, .height = 10.0F}));
    EXPECT_TRUE(scheduler.frameDue());
}

TEST(Label, InvalidTextKeepsTheOldText) {
    Harness h;
    const std::unique_ptr<Label> label = h.make("Hi");
    ASSERT_NE(label, nullptr);
    const Expected<void> set = label->setText("\xFF");
    ASSERT_FALSE(set.has_value());
    EXPECT_EQ(set.error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(label->text(), "Hi");
    EXPECT_EQ(label->measure(BoxConstraints::unbounded()), (Size{.width = 10.0F, .height = 10.0F}));
}

TEST(Label, UnknownFontFailsCreation) {
    Harness h;
    TextStyle style = h.style();
    style.font = FontId{.value = 99};
    const Expected<std::unique_ptr<Label>> label = Label::create(h.context, h.engine, style, "x");
    ASSERT_FALSE(label.has_value());
    EXPECT_EQ(label.error().code(), ErrorCode::NotFound);
}

TEST(Label, ColorChangesTheDrawnRun) {
    Harness h;
    const std::unique_ptr<Label> label = h.make("Hi");
    ASSERT_NE(label, nullptr);
    label->setColor(kRed);
    EXPECT_EQ(drawnRun(*label, Size{.width = 20.0F, .height = 10.0F}).color, kRed);
}

TEST(Label, AutomationNameIsItsText) {
    Harness h;
    const std::unique_ptr<Label> label = h.make("Hi");
    ASSERT_NE(label, nullptr);
    EXPECT_EQ(label->automationSnapshot().info.role, AutomationRole::Label);
    EXPECT_EQ(label->automationSnapshot().info.name, "Hi");
}

/// Puts `label` in a root of `width` x 100, at the height it measures.
void layOut(Label& label, float width) {
    ASSERT_TRUE(coil::layout::layoutRoot(label, {.width = width, .height = 100.0F}).has_value());
}

TEST(Label, WrapsToTheRoomItGets) {
    UiContext context;
    FakeTextEngine engine;
    auto label =
        Label::create(context, engine, {.font = engine.addFont({}), .size = 20.0F}, "aaa bbb ccc");
    ASSERT_TRUE(label.has_value());
    layOut(**label, 70.0F);
    EXPECT_EQ((*label)->lines().lines.size(), 1U) << "by default a line is clipped";
    (*label)->setFlow(coil::render::TextFlow::Wrap);
    layOut(**label, 70.0F);
    EXPECT_EQ((*label)->lines().lines.size(), 2U);
    EXPECT_EQ((*label)->measuredSize().height, 100.0F) << "the root is tight";
    layOut(**label, 30.0F);
    EXPECT_EQ((*label)->lines().lines.size(), 3U);
    layOut(**label, 200.0F);
    EXPECT_EQ((*label)->lines().lines.size(), 1U);
    ASSERT_TRUE((*label)->setText("a\nb").has_value());
    layOut(**label, 200.0F);
    EXPECT_EQ((*label)->lines().lines.size(), 2U);
    (*label)->setFlow(coil::render::TextFlow::Wrap, 1);
    EXPECT_EQ((*label)->lines().size.width, 20.0F) << "a and an ellipsis";
}

} // namespace
