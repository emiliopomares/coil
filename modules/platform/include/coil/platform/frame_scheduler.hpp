#pragma once

#include <coil/platform/clock.hpp>

#include <cstddef>
#include <optional>

namespace coil::platform {

class FrameScheduler;

/// Keeps its FrameScheduler in continuous mode while alive (SPEC-0047 rule 4). Move-only; a
/// moved-from token keeps nothing. Must not outlive its scheduler.
class ContinuousFrames {
public:
    ContinuousFrames(ContinuousFrames&& other) noexcept;
    ContinuousFrames& operator=(ContinuousFrames&& other) noexcept;
    ContinuousFrames(const ContinuousFrames&) = delete;
    ContinuousFrames& operator=(const ContinuousFrames&) = delete;
    ~ContinuousFrames();

private:
    friend class FrameScheduler;

    explicit ContinuousFrames(FrameScheduler& scheduler) noexcept;

    /// Drops this token's request, if it holds one.
    void release() noexcept;

    FrameScheduler* m_scheduler;
};

/// Decides when frames are due and how long the loop may wait (SPEC-0047). Not copyable or movable.
class FrameScheduler {
public:
    /// Paces frames at most once per `frameInterval`. Preconditions: `frameInterval` > 0; `clock`
    /// outlives the scheduler.
    FrameScheduler(const Clock& clock, Clock::Duration frameInterval);

    /// Precondition: no ContinuousFrames token is alive.
    ~FrameScheduler();

    FrameScheduler(const FrameScheduler&) = delete;
    FrameScheduler& operator=(const FrameScheduler&) = delete;
    FrameScheduler(FrameScheduler&&) = delete;
    FrameScheduler& operator=(FrameScheduler&&) = delete;

    /// Asks for one frame (rule 2). Requests before the frame is rendered coalesce.
    void requestFrame();

    /// Asks for a frame after the one that is being rendered, e.g. from a widget that is moving.
    /// A requestFrame() made while rendering is for that frame, and over with it.
    void requestNextFrame();

    /// Asks for one frame once `delay` has passed, e.g. to blink a caret or show a tooltip. Of
    /// several such requests the earliest counts; a frame rendered before then leaves it pending.
    /// Precondition: `delay` >= 0.
    void requestFrameAfter(Clock::Duration delay);

    /// Continuous mode until the returned token is destroyed (rule 4).
    [[nodiscard]] ContinuousFrames requestContinuous();

    /// Whether at least one ContinuousFrames token is alive (rule 4).
    [[nodiscard]] bool isContinuous() const noexcept;

    /// Whether a frame should be rendered now (rules 1-4).
    [[nodiscard]] bool frameDue() const;

    /// Now, by the clock that paces the frames.
    [[nodiscard]] Clock::TimePoint now() const;

    /// Says that a frame starts to be rendered: the delays that are over are for this frame, and
    /// those asked for or ending before frameRendered() get another one. Optional.
    void frameBegins();

    /// Records that a frame was rendered now and clears the one-shot request (rule 5).
    void frameRendered();

    /// How long the loop may wait: nothing when no frame is wanted, zero when one may render now,
    /// otherwise the time until it may (rule 6). Fits IterationResult::wait.
    [[nodiscard]] std::optional<Clock::Duration> waitBudget() const;

private:
    friend class ContinuousFrames;

    const Clock* m_clock;
    Clock::Duration m_interval;
    bool m_requested = false;
    bool m_nextRequested = false;
    bool m_rendering = false;                 ///< Between frameBegins() and frameRendered().
    std::optional<Clock::TimePoint> m_wakeAt; ///< See requestFrameAfter.
    std::optional<Clock::TimePoint> m_lastFrame;
    std::size_t m_tokens = 0;
};

} // namespace coil::platform
