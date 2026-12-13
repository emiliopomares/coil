// EventLog: timed lines, merged pointer moves, a capacity, a listener and an echo; describe()
// names every window and input event.
#include "event_log.hpp"

#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/window_system.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using coil::platform::Key;
using coil::platform::KeyPressed;
using coil::platform::KeyReleased;
using coil::platform::PointerButton;
using coil::platform::PointerMoved;
using coil::platform::PointerPressed;
using coil::platform::PointerReleased;
using coil::platform::PointerScrolled;
using coil::platform::TextEntered;
using coil::platform::WindowId;
using coil::platform::testing::FakeClock;
using std::chrono::milliseconds;
using viewport_demo::describe;
using viewport_demo::EventLog;
using viewport_demo::keyName;
using viewport_demo::LogLine;
using viewport_demo::mergeKey;

constexpr WindowId kWindow{.value = 1};

std::vector<std::string> displayed(const EventLog& log) {
    std::vector<std::string> lines;
    for (const LogLine& line : log.lines()) {
        lines.push_back(line.display());
    }
    return lines;
}

TEST(EventLog, TimesEachLineFromTheLogsCreation) {
    FakeClock clock{FakeClock::TimePoint{std::chrono::seconds{100}}};
    EventLog log{clock};
    log.add("first");
    ASSERT_TRUE(clock.advance(milliseconds{1250}));
    log.add("second");
    EXPECT_EQ(displayed(log), (std::vector<std::string>{"    0.000  first", "    1.250  second"}));
}

TEST(EventLog, MergesConsecutiveEventsWithTheSameKey) {
    FakeClock clock;
    EventLog log{clock};
    log.add("moved to (1, 1)", "move");
    ASSERT_TRUE(clock.advance(milliseconds{500}));
    log.add("moved to (2, 2)", "move");
    log.add("pressed");
    log.add("moved to (3, 3)", "move");
    EXPECT_EQ(displayed(log),
              (std::vector<std::string>{"    0.500  moved to (2, 2)  (x2)", "    0.500  pressed",
                                        "    0.500  moved to (3, 3)"}));
    // Lines without a key never merge.
    log.add("pressed");
    log.add("pressed");
    EXPECT_EQ(log.lines().size(), 5U);
}

TEST(EventLog, DropsTheOldestLinesPastItsCapacity) {
    FakeClock clock;
    EventLog log{clock, 2};
    log.add("a");
    log.add("b");
    log.add("c");
    ASSERT_EQ(log.lines().size(), 2U);
    EXPECT_EQ(log.lines().front().text, "b");
    EXPECT_EQ(log.lines().back().text, "c");
}

TEST(EventLog, TellsItsListenerAndEchoesEveryEvent) {
    FakeClock clock;
    EventLog log{clock};
    std::vector<std::pair<std::string, bool>> heard;
    std::vector<std::string> echoed;
    log.setListener(
        [&heard](const LogLine& line, bool replaced) { heard.emplace_back(line.text, replaced); });
    log.setEcho([&echoed](std::string_view line) { echoed.emplace_back(line); });
    log.add("moved", "move");
    log.add("moved again", "move");
    EXPECT_EQ(heard,
              (std::vector<std::pair<std::string, bool>>{{"moved", false}, {"moved again", true}}));
    // The echo gets each event on its own, not the merged line.
    EXPECT_EQ(echoed, (std::vector<std::string>{"    0.000  moved", "    0.000  moved again"}));
    log.setListener({});
    log.setEcho({});
    log.add("unheard");
    EXPECT_EQ(heard.size(), 2U);
    EXPECT_EQ(echoed.size(), 2U);
}

TEST(EventLog, DescribesWindowEvents) {
    EXPECT_EQ(describe(coil::platform::WindowEvent{coil::platform::CloseRequested{kWindow}}),
              "window close requested");
    EXPECT_EQ(describe(coil::platform::WindowEvent{coil::platform::Resized{
                  .window = kWindow, .size = {.width = 800, .height = 600}}}),
              "window resized to 800 x 600");
    EXPECT_EQ(describe(coil::platform::WindowEvent{
                  coil::platform::ScaleChanged{.window = kWindow, .scale = 2.0F}}),
              "window scale changed to 2.00");
}

TEST(EventLog, DescribesInputEvents) {
    using coil::platform::RawInputEvent;
    EXPECT_EQ(
        describe(RawInputEvent{PointerMoved{
            .window = kWindow, .pointer = {.value = 1}, .position = {.x = 10.4F, .y = 20.0F}}}),
        "pointer 1 moved to (10, 20)");
    EXPECT_EQ(describe(RawInputEvent{PointerPressed{.window = kWindow,
                                                    .pointer = {.value = 1},
                                                    .button = PointerButton::Secondary,
                                                    .position = {.x = 3.0F, .y = 4.0F},
                                                    .modifiers = {.shift = true, .super = true}}}),
              "pointer 1 pressed Secondary at (3, 4) +Shift +Super");
    EXPECT_EQ(describe(RawInputEvent{PointerReleased{.window = kWindow,
                                                     .pointer = {.value = 2},
                                                     .button = PointerButton::Primary,
                                                     .position = {.x = 3.0F, .y = 4.0F}}}),
              "pointer 2 released Primary at (3, 4)");
    EXPECT_EQ(describe(RawInputEvent{PointerScrolled{.window = kWindow,
                                                     .pointer = {.value = 1},
                                                     .position = {.x = 5.0F, .y = 6.0F},
                                                     .deltaY = -1.5F}}),
              "pointer 1 scrolled (0.00, -1.50) at (5, 6)");
    EXPECT_EQ(describe(RawInputEvent{KeyPressed{.window = kWindow,
                                                .key = Key::Escape,
                                                .modifiers = {.control = true},
                                                .repeat = true}}),
              "key pressed Escape +Control (repeat)");
    EXPECT_EQ(describe(RawInputEvent{KeyReleased{.window = kWindow, .key = Key::Digit7}}),
              "key released Digit7");
    EXPECT_EQ(describe(RawInputEvent{TextEntered{.window = kWindow, .text = "é"}}),
              "text entered \"é\"");
    EXPECT_EQ(describe(RawInputEvent{coil::platform::FilesDropped{
                  .window = kWindow, .position = {.x = 5, .y = 6}, .paths = {"a.png"}}}),
              "1 file dropped at (5, 6)");
    EXPECT_EQ(describe(RawInputEvent{coil::platform::FilesDropped{
                  .window = kWindow, .position = {.x = 5, .y = 6}, .paths = {"a.png", "b.png"}}}),
              "2 files dropped at (5, 6)");
}

TEST(EventLog, OnlyPointerMovesMerge) {
    using coil::platform::RawInputEvent;
    EXPECT_EQ(mergeKey(RawInputEvent{PointerMoved{}}), "pointer moved");
    EXPECT_TRUE(mergeKey(RawInputEvent{PointerPressed{}}).empty());
    EXPECT_TRUE(mergeKey(RawInputEvent{KeyPressed{}}).empty());
}

TEST(EventLog, NamesEveryKey) {
    EXPECT_EQ(keyName(Key::A), "A");
    EXPECT_EQ(keyName(Key::Z), "Z");
    EXPECT_EQ(keyName(Key::Digit0), "Digit0");
    EXPECT_EQ(keyName(Key::F12), "F12");
    EXPECT_EQ(keyName(Key::Enter), "Enter");
    EXPECT_EQ(keyName(Key::PageDown), "PageDown");
    EXPECT_EQ(keyName(Key::Super), "Super");
}

} // namespace
