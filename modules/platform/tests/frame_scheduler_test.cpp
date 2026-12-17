// SPEC-0047: FrameScheduler and ContinuousFrames.
#include <coil/foundation/error.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Expected;
using coil::platform::AppDelegate;
using coil::platform::Clock;
using coil::platform::CloseRequested;
using coil::platform::ContinuousFrames;
using coil::platform::FrameScheduler;
using coil::platform::IterationResult;
using coil::platform::OwnLoopRunner;
using coil::platform::WindowEvent;
using coil::platform::WindowId;
using coil::platform::WindowSize;
using coil::platform::testing::FakeClock;
using coil::platform::testing::FakeWindowSystem;

constexpr Clock::Duration kInterval = std::chrono::milliseconds{16};

Clock::Duration ms(int count) {
    return std::chrono::milliseconds{count};
}

/// Advances `clock` by `step`, failing the test on error.
void advance(FakeClock& clock, Clock::Duration step) {
    const Expected<void> advanced = clock.advance(step);
    EXPECT_TRUE(advanced.has_value()) << "advance failed";
}

TEST(FrameScheduler, AC1_IdleByDefault) {
    FakeClock clock;
    {
        // Control: a requested frame is due, so a scheduler that is never due can't pass.
        FrameScheduler control{clock, kInterval};
        control.requestFrame();
        ASSERT_TRUE(control.frameDue());
    }
    const FrameScheduler scheduler{clock, kInterval};
    EXPECT_FALSE(scheduler.frameDue());
    EXPECT_FALSE(scheduler.isContinuous());
    EXPECT_EQ(scheduler.waitBudget(), std::nullopt);
}

TEST(FrameScheduler, AC2_RequestsCoalesceIntoOneFrame) {
    FakeClock clock;
    FrameScheduler scheduler{clock, kInterval};
    scheduler.requestFrame();
    scheduler.requestFrame();
    EXPECT_TRUE(scheduler.frameDue());
    EXPECT_EQ(scheduler.waitBudget(), Clock::Duration::zero());

    scheduler.frameRendered();
    EXPECT_FALSE(scheduler.frameDue());
    EXPECT_EQ(scheduler.waitBudget(), std::nullopt);
}

TEST(FrameScheduler, AC3_FramesArePaced) {
    FakeClock clock;
    FrameScheduler scheduler{clock, kInterval};
    scheduler.frameRendered();

    advance(clock, ms(5));
    scheduler.requestFrame();
    EXPECT_FALSE(scheduler.frameDue());
    EXPECT_EQ(scheduler.waitBudget(), ms(11));

    advance(clock, ms(11));
    EXPECT_TRUE(scheduler.frameDue());
    EXPECT_EQ(scheduler.waitBudget(), Clock::Duration::zero());
}

TEST(FrameScheduler, AC4_ContinuousWhileTokenLives) {
    FakeClock clock;
    FrameScheduler scheduler{clock, kInterval};
    std::optional<ContinuousFrames> token{scheduler.requestContinuous()};
    EXPECT_TRUE(scheduler.isContinuous());
    EXPECT_TRUE(scheduler.frameDue());

    scheduler.frameRendered();
    EXPECT_FALSE(scheduler.frameDue());
    EXPECT_EQ(scheduler.waitBudget(), kInterval);

    advance(clock, kInterval);
    EXPECT_TRUE(scheduler.frameDue());

    token.reset();
    scheduler.frameRendered();
    EXPECT_FALSE(scheduler.isContinuous());
    EXPECT_EQ(scheduler.waitBudget(), std::nullopt);
}

TEST(FrameScheduler, AC5_TokensCountAndMove) {
    FakeClock clock;
    FrameScheduler scheduler{clock, kInterval};

    std::optional<ContinuousFrames> first{scheduler.requestContinuous()};
    std::optional<ContinuousFrames> second{scheduler.requestContinuous()};
    first.reset();
    EXPECT_TRUE(scheduler.isContinuous());
    second.reset();
    EXPECT_FALSE(scheduler.isContinuous());

    std::optional<ContinuousFrames> moved{scheduler.requestContinuous()};
    std::optional<ContinuousFrames> target;
    target.emplace(std::move(*moved));
    moved.reset();
    EXPECT_TRUE(scheduler.isContinuous());

    // Move-assigning over a live token releases that token's request.
    std::optional<ContinuousFrames> other{scheduler.requestContinuous()};
    *target = std::move(*other);
    other.reset();
    EXPECT_TRUE(scheduler.isContinuous());
    target.reset();
    EXPECT_FALSE(scheduler.isContinuous());
}

/// Renders whenever a frame is due, holding continuous mode for its first `frames` frames, and
/// quits on a close request.
class AnimatingDelegate final : public AppDelegate {
public:
    AnimatingDelegate(const Clock& clock, FrameScheduler& scheduler, std::size_t frames)
        : m_clock{&clock}
        , m_scheduler{&scheduler}
        , m_frames{frames}
        , m_token{scheduler.requestContinuous()} {}

    [[nodiscard]] Expected<IterationResult> iterate(std::span<const WindowEvent> events) override {
        if (std::ranges::any_of(events, [](const WindowEvent& event) {
                return std::holds_alternative<CloseRequested>(event);
            })) {
            return IterationResult{.wait = std::nullopt, .quit = true};
        }
        if (m_scheduler->frameDue()) {
            m_rendered.push_back(m_clock->now());
            m_scheduler->frameRendered();
            if (m_rendered.size() == m_frames) {
                m_token.reset();
            }
        }
        return IterationResult{.wait = m_scheduler->waitBudget(), .quit = false};
    }

    [[nodiscard]] const std::vector<Clock::TimePoint>& rendered() const { return m_rendered; }

private:
    const Clock* m_clock;
    FrameScheduler* m_scheduler;
    std::size_t m_frames;
    std::optional<ContinuousFrames> m_token;
    std::vector<Clock::TimePoint> m_rendered;
};

TEST(FrameScheduler, AC6_DrivesTheOwnLoop) {
    FakeClock clock;
    FakeWindowSystem windows{clock};
    const Expected<WindowId> window = windows.createWindow(
        {.title = "w", .size = WindowSize{.width = 100, .height = 100}, .resizable = false});
    ASSERT_TRUE(window.has_value());
    static_cast<void>(windows.pollEvents());
    const Clock::TimePoint start = clock.now();

    FrameScheduler scheduler{clock, kInterval};
    AnimatingDelegate delegate{clock, scheduler, 4};
    int waits = 0;
    // Closes once the animation is over and the loop waits idle; the cap ends a broken loop.
    windows.setWaitHook([&] {
        if (delegate.rendered().size() == 4 || ++waits > 10) {
            const Expected<void> closed = windows.requestClose(*window);
            EXPECT_TRUE(closed.has_value());
        }
    });
    OwnLoopRunner runner{windows};

    EXPECT_TRUE(runner.run(delegate).has_value());
    EXPECT_EQ(delegate.rendered(), (std::vector<Clock::TimePoint>{start, start + ms(16),
                                                                  start + ms(32), start + ms(48)}));
    EXPECT_EQ(clock.now(), start + ms(48));
}

TEST(FrameScheduler, ADelayedRequestIsDueWhenItsTimeComes) {
    FakeClock clock;
    FrameScheduler scheduler{clock, kInterval};
    scheduler.requestFrameAfter(ms(500));
    scheduler.requestFrameAfter(ms(200));
    EXPECT_EQ(scheduler.waitBudget(), ms(200)) << "the earliest one counts";
    scheduler.requestFrame();
    EXPECT_TRUE(scheduler.frameDue());
    scheduler.frameRendered();
    EXPECT_EQ(scheduler.waitBudget(), ms(200)) << "an earlier frame does not use it up";
    advance(clock, ms(200));
    EXPECT_TRUE(scheduler.frameDue());
    scheduler.frameRendered();
    EXPECT_EQ(scheduler.waitBudget(), std::nullopt);
    scheduler.requestFrameAfter(ms(1));
    EXPECT_EQ(scheduler.waitBudget(), ms(16)) << "frames keep their distance";
}

TEST(FrameScheduler, ANextFrameOutlivesTheOneBeingRendered) {
    FakeClock clock;
    FrameScheduler scheduler(clock, kInterval);
    scheduler.frameBegins();
    scheduler.requestFrame();
    scheduler.frameRendered();
    EXPECT_EQ(scheduler.waitBudget(), std::nullopt) << "that one was for the frame itself";
    scheduler.frameBegins();
    scheduler.requestNextFrame();
    scheduler.frameRendered();
    EXPECT_EQ(scheduler.waitBudget(), kInterval);
    advance(clock, kInterval);
    scheduler.frameRendered();
    EXPECT_EQ(scheduler.waitBudget(), std::nullopt) << "just once";
}

TEST(FrameScheduler, ADelayThatEndsWhileAFrameIsRenderedGetsAnotherFrame) {
    FakeClock clock;
    FrameScheduler scheduler(clock, kInterval);
    scheduler.frameBegins();
    scheduler.requestFrameAfter(ms(2));
    advance(clock, ms(5));
    EXPECT_EQ(scheduler.now(), clock.now());
    scheduler.frameRendered();
    EXPECT_EQ(scheduler.waitBudget(), kInterval);
}

TEST(FrameScheduler, AFrameForADelayCanAskForTheNextDelay) {
    FakeClock clock;
    FrameScheduler scheduler(clock, kInterval);
    scheduler.requestFrameAfter(ms(500));
    for (int blink = 0; blink < 3; ++blink) {
        advance(clock, ms(500));
        EXPECT_TRUE(scheduler.frameDue());
        scheduler.frameBegins();
        EXPECT_TRUE(scheduler.frameDue()) << "until it is rendered";
        scheduler.requestFrameAfter(ms(500));
        scheduler.frameRendered();
        EXPECT_EQ(scheduler.waitBudget(), ms(500));
    }
}

TEST(FrameSchedulerDeathTest, AC7_Preconditions) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            const FakeClock clock;
            const FrameScheduler scheduler(clock, Clock::Duration::zero());
        },
        "precondition failed");
    EXPECT_DEATH(
        {
            const FakeClock clock;
            auto scheduler = std::make_unique<FrameScheduler>(clock, kInterval);
            const ContinuousFrames token = scheduler->requestContinuous();
            scheduler.reset();
        },
        "precondition failed");
}

} // namespace
