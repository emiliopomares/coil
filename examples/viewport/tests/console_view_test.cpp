// ConsoleView: an event log's newest lines at the bottom, following new ones; the wheel scrolls
// back, and there the view stays put as lines arrive.
#include "console_view.hpp"
#include "event_log.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/widgets/label.hpp>

#include <gtest/gtest.h>

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace {

using coil::core::IntentRouter;
using coil::core::Scroll;
using coil::core::UiContext;
using coil::foundation::Size;
using coil::platform::testing::FakeClock;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::testing::FakeTextEngine;
using viewport_demo::ConsoleView;
using viewport_demo::EventLog;

constexpr coil::platform::WindowId kWindow{.value = 1};

/// Font size 10: lines 10 high, rows 13 apart; a 200 x 55 console (8 padding top and bottom)
/// shows 3 rows.
struct Harness {
    Harness() { relayout(); }

    void relayout() const {
        EXPECT_TRUE(coil::layout::layoutRoot(*view, Size{.width = 200, .height = 55}));
    }

    void scroll(float deltaY) {
        static_cast<void>(router.route(
            Scroll{.window = kWindow, .position = {.x = 50, .y = 20}, .deltaY = deltaY}));
    }

    UiContext context;
    FakeTextEngine engine;
    coil::render::FontId font = engine.addFont({});
    FakeClock clock;
    EventLog log{clock};
    std::optional<coil::Error> reported;
    std::unique_ptr<ConsoleView> view = std::make_unique<ConsoleView>(
        context, engine,
        coil::widgets::TextStyle{
            .font = font, .size = 10.0F, .color = coil::render::Color::fromRgba8(200, 200, 200)},
        log, [this](const coil::Error& error) { reported = error; });
    IntentRouter router{context, view->handle()};
};

std::vector<std::string> lines(std::initializer_list<const char*> texts) {
    std::vector<std::string> out;
    for (const char* text : texts) {
        out.push_back(std::string{"    0.000  "} + text);
    }
    return out;
}

TEST(ConsoleView, ShowsTheNewestLinesAtTheBottom) {
    Harness h;
    for (const char* text : {"a", "b", "c", "d", "e"}) {
        h.log.add(text);
    }
    EXPECT_EQ(h.view->visibleLines(), lines({"c", "d", "e"}));
    EXPECT_EQ(h.view->linesFromBottom(), 0U);
    EXPECT_FALSE(h.reported.has_value());
}

TEST(ConsoleView, TheWheelScrollsBackAndTheViewStaysOnItsLines) {
    Harness h;
    for (const char* text : {"a", "b", "c", "d", "e"}) {
        h.log.add(text);
    }
    h.scroll(1.0F); // 3 lines up, but only 2 are hidden
    EXPECT_EQ(h.view->linesFromBottom(), 2U);
    EXPECT_EQ(h.view->visibleLines(), lines({"a", "b", "c"}));
    h.log.add("f");
    EXPECT_EQ(h.view->visibleLines(), lines({"a", "b", "c"}));
    h.scroll(-1.0F);
    EXPECT_EQ(h.view->linesFromBottom(), 0U);
    EXPECT_EQ(h.view->visibleLines(), lines({"d", "e", "f"}));
    // At the bottom it follows again.
    h.log.add("g");
    EXPECT_EQ(h.view->visibleLines(), lines({"e", "f", "g"}));
}

TEST(ConsoleView, AMergedEventUpdatesTheLastLine) {
    Harness h;
    h.log.add("moved to (1, 1)", "move");
    h.log.add("moved to (2, 2)", "move");
    EXPECT_EQ(h.view->visibleLines(), lines({"moved to (2, 2)  (x2)"}));
}

TEST(ConsoleView, ShowsLinesLoggedBeforeItAndStopsListeningWhenGone) {
    Harness h;
    h.log.add("a");
    auto later = std::make_unique<ConsoleView>(
        h.context, h.engine, coil::widgets::TextStyle{.font = h.font, .size = 10.0F}, h.log,
        [](const coil::Error&) {});
    ASSERT_TRUE(coil::layout::layoutRoot(*later, Size{.width = 200, .height = 55}));
    EXPECT_EQ(later->visibleLines(), lines({"a"}));
    later.reset();
    h.log.add("b"); // no listener left to call
    EXPECT_EQ(h.log.lines().size(), 2U);
}

TEST(ConsoleView, DrawsTheRowsUpFromTheBottomPadding) {
    Harness h;
    h.log.add("a");
    h.log.add("b");
    const coil::foundation::Expected<coil::render::MeasuredText> baseline =
        coil::render::measureText(h.engine, h.font, 10.0F, "a");
    ASSERT_TRUE(baseline.has_value());
    DrawList list;
    h.view->paintTree(list);
    std::vector<float> baselines;
    for (const auto& command : list.commands()) {
        if (const auto* run = std::get_if<DrawGlyphRun>(&command)) {
            baselines.push_back(run->origin.y - baseline->baseline);
        }
    }
    // Two rows of 13 end 8 above the bottom (55): tops at 21 and 34.
    EXPECT_EQ(baselines, (std::vector<float>{21.0F, 34.0F}));
}

} // namespace
