// SPEC-0046: AppDelegate / AppRunner ports and OwnLoopRunner.
#include <coil/foundation/error.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::makeUnexpected;
using coil::platform::AppDelegate;
using coil::platform::Clock;
using coil::platform::IterationResult;
using coil::platform::OwnLoopRunner;
using coil::platform::PointerMoved;
using coil::platform::RawInputEvent;
using coil::platform::Resized;
using coil::platform::WindowEvent;
using coil::platform::WindowId;
using coil::platform::WindowSize;
using coil::platform::testing::FakeClock;
using coil::platform::testing::FakeWindowSystem;

/// Durations used by the tests.
constexpr Clock::Duration k16Ms = std::chrono::milliseconds{16};
/// From this wait-hook call on, the idle tests queue a close request on every wait, so a faulty
/// runner still ends.
constexpr int kSafetyWait = 5;

/// One call to the delegate: when it happened and what it saw.
struct Call {
    Clock::TimePoint time;
    std::vector<WindowEvent> events;
};

/// Records each iteration and returns the scripted results in order; once the script is used up it
/// quits, so a faulty runner cannot loop forever.
class ScriptedDelegate final : public AppDelegate {
public:
    ScriptedDelegate(const Clock& clock, std::vector<Expected<IterationResult>> script)
        : m_clock{&clock}
        , m_script{std::move(script)} {}

    [[nodiscard]] Expected<IterationResult> iterate(std::span<const WindowEvent> events) override {
        m_calls.push_back(Call{.time = m_clock->now(), .events = {events.begin(), events.end()}});
        if (m_next < m_script.size()) {
            return m_script.at(m_next++);
        }
        return IterationResult{.wait = std::nullopt, .quit = true};
    }

    [[nodiscard]] const std::vector<Call>& calls() const { return m_calls; }

private:
    const Clock* m_clock;
    std::vector<Expected<IterationResult>> m_script;
    std::size_t m_next = 0;
    std::vector<Call> m_calls;
};

/// A fake window system on its own clock, with one resizable window and no pending events.
struct Fixture {
    Fixture() {
        const Expected<WindowId> created = windows.createWindow(
            {.title = "w", .size = WindowSize{.width = 100, .height = 100}, .resizable = true});
        EXPECT_TRUE(created.has_value()) << "createWindow failed";
        window = created.value_or(WindowId{});
        static_cast<void>(windows.pollEvents());
        start = clock.now();
    }

    /// Queues a user resize of the window.
    void resize() {
        const Expected<void> resized =
            windows.userResize(window, WindowSize{.width = 120, .height = 80});
        EXPECT_TRUE(resized.has_value()) << "userResize failed";
    }

    /// Queues a close request for the window (an event on every call, unlike a repeated resize).
    void requestClose() {
        const Expected<void> requested = windows.requestClose(window);
        EXPECT_TRUE(requested.has_value()) << "requestClose failed";
    }

    FakeClock clock;
    FakeWindowSystem windows{clock};
    WindowId window;
    Clock::TimePoint start;
};

IterationResult waitFor(Clock::Duration wait) {
    return IterationResult{.wait = wait, .quit = false};
}

IterationResult waitForEvents() {
    return IterationResult{.wait = std::nullopt, .quit = false};
}

IterationResult quit() {
    return IterationResult{.wait = std::nullopt, .quit = true};
}

bool isOneResize(const std::vector<WindowEvent>& events) {
    return events.size() == 1 && std::holds_alternative<Resized>(events.front());
}

TEST(OwnLoopRunner, AC1_FirstIterationDoesNotWait) {
    Fixture fx;
    fx.resize();
    ScriptedDelegate delegate{fx.clock, {quit()}};
    OwnLoopRunner runner{fx.windows};

    EXPECT_TRUE(runner.run(delegate).has_value());
    ASSERT_EQ(delegate.calls().size(), 1U);
    EXPECT_EQ(delegate.calls().front().time, fx.start);
    EXPECT_TRUE(isOneResize(delegate.calls().front().events));
}

TEST(OwnLoopRunner, AC2_TimedWaitThenIterate) {
    {
        Fixture fx;
        ScriptedDelegate delegate{fx.clock, {waitFor(k16Ms), quit()}};
        OwnLoopRunner runner{fx.windows};
        EXPECT_TRUE(runner.run(delegate).has_value());
        ASSERT_EQ(delegate.calls().size(), 2U);
        EXPECT_EQ(delegate.calls().at(1).time, fx.start + k16Ms);
        EXPECT_TRUE(delegate.calls().at(1).events.empty());
    }
    {
        Fixture fx;
        bool delivered = false;
        fx.windows.setWaitHook([&fx, &delivered] {
            if (!delivered) {
                delivered = true;
                fx.resize();
            }
        });
        ScriptedDelegate delegate{fx.clock, {waitFor(k16Ms), quit()}};
        OwnLoopRunner runner{fx.windows};
        EXPECT_TRUE(runner.run(delegate).has_value());
        ASSERT_EQ(delegate.calls().size(), 2U);
        EXPECT_EQ(delegate.calls().at(1).time, fx.start);
        EXPECT_TRUE(isOneResize(delegate.calls().at(1).events));
    }
}

TEST(OwnLoopRunner, AC3_EveryIdleWakeIterates) {
    Fixture fx;
    int waits = 0;
    fx.windows.setWaitHook([&fx, &waits] {
        if (++waits >= kSafetyWait) {
            fx.requestClose(); // Safety stop: a runner that ignores empty wakes still ends.
        }
    });
    ScriptedDelegate delegate{fx.clock, {waitForEvents(), waitForEvents(), quit()}};
    OwnLoopRunner runner{fx.windows};

    EXPECT_TRUE(runner.run(delegate).has_value());
    ASSERT_EQ(delegate.calls().size(), 3U);
    EXPECT_EQ(delegate.calls().at(0).time, fx.start);
    EXPECT_EQ(delegate.calls().at(1).time, fx.start + OwnLoopRunner::kIdleWait);
    EXPECT_EQ(delegate.calls().at(2).time, fx.start + 2 * OwnLoopRunner::kIdleWait);
    EXPECT_TRUE(delegate.calls().at(1).events.empty());
    EXPECT_TRUE(delegate.calls().at(2).events.empty());
}

TEST(OwnLoopRunner, AC4_ZeroWaitPolls) {
    Fixture fx;
    int waits = 0;
    fx.windows.setWaitHook([&waits] { ++waits; });
    ScriptedDelegate delegate{
        fx.clock,
        {waitFor(Clock::Duration::zero()), waitFor(std::chrono::milliseconds{-5}), quit()}};
    OwnLoopRunner runner{fx.windows};

    EXPECT_TRUE(runner.run(delegate).has_value());
    ASSERT_EQ(delegate.calls().size(), 3U);
    for (const Call& call : delegate.calls()) {
        EXPECT_EQ(call.time, fx.start);
    }
    EXPECT_EQ(waits, 0);
}

TEST(OwnLoopRunner, AC5_QuitAndErrorEndTheLoop) {
    {
        Fixture fx;
        ScriptedDelegate delegate{
            fx.clock,
            {waitFor(Clock::Duration::zero()), IterationResult{.wait = k16Ms, .quit = true}}};
        OwnLoopRunner runner{fx.windows};
        EXPECT_TRUE(runner.run(delegate).has_value());
        EXPECT_EQ(delegate.calls().size(), 2U);
        EXPECT_EQ(fx.clock.now(), fx.start);
    }
    {
        Fixture fx;
        ScriptedDelegate delegate{fx.clock, {makeUnexpected(ErrorCode::Unavailable, "down")}};
        OwnLoopRunner runner{fx.windows};
        const Expected<void> result = runner.run(delegate);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().code(), ErrorCode::Unavailable);
        EXPECT_EQ(delegate.calls().size(), 1U);
    }
}

/// Waits for events on its first iteration and quits on its second; records, on each call, the
/// time, the window events and whether the raw input pending in `windows` holds a pointer move.
class InputDelegate final : public AppDelegate {
public:
    explicit InputDelegate(FakeWindowSystem& windows)
        : m_windows{&windows} {}

    [[nodiscard]] Expected<IterationResult> iterate(std::span<const WindowEvent> events) override {
        m_calls.push_back(
            Call{.time = m_windows->clock().now(), .events = {events.begin(), events.end()}});
        const std::vector<RawInputEvent> input = m_windows->pollInput();
        m_sawMove.push_back(std::ranges::any_of(input, [](const RawInputEvent& raw) {
            return std::holds_alternative<PointerMoved>(raw);
        }));
        return m_calls.size() == 1 ? waitForEvents() : quit();
    }

    [[nodiscard]] const std::vector<Call>& calls() const { return m_calls; }

    [[nodiscard]] const std::vector<bool>& sawMove() const { return m_sawMove; }

private:
    FakeWindowSystem* m_windows;
    std::vector<Call> m_calls;
    std::vector<bool> m_sawMove;
};

TEST(OwnLoopRunner, AC7_InputWakesTheIdleLoop) {
    Fixture fx;
    int waits = 0;
    fx.windows.setWaitHook([&fx, &waits] {
        ++waits;
        if (waits == 1) {
            const Expected<void> injected = fx.windows.injectInput(
                PointerMoved{.window = fx.window, .position = {.x = 1.0F, .y = 2.0F}});
            EXPECT_TRUE(injected.has_value()) << "injectInput failed";
        }
        if (waits >= kSafetyWait) {
            fx.requestClose(); // Safety stop: a runner that ignores input wakes still ends.
        }
    });
    InputDelegate delegate{fx.windows};
    OwnLoopRunner runner{fx.windows};

    EXPECT_TRUE(runner.run(delegate).has_value());
    ASSERT_EQ(delegate.calls().size(), 2U);
    EXPECT_EQ(delegate.calls().at(1).time, fx.start);
    EXPECT_TRUE(delegate.calls().at(1).events.empty());
    EXPECT_EQ(delegate.sawMove(), (std::vector<bool>{false, true}));
}

/// Calls run() on its own runner from inside an iteration.
class NestingDelegate final : public AppDelegate {
public:
    explicit NestingDelegate(OwnLoopRunner& runner)
        : m_runner{&runner} {}

    [[nodiscard]] Expected<IterationResult>
    iterate(std::span<const WindowEvent> /*events*/) override {
        const bool nested = m_runner->run(*this).has_value();
        static_cast<void>(nested);
        return quit();
    }

private:
    OwnLoopRunner* m_runner;
};

TEST(OwnLoopRunnerDeathTest, AC6_NestedRunDies) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            Fixture fx;
            OwnLoopRunner runner(fx.windows);
            NestingDelegate delegate(runner);
            const bool ran = runner.run(delegate).has_value();
            static_cast<void>(ran);
        },
        "precondition failed");
}

} // namespace
