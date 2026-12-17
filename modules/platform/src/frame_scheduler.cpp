#include <coil/foundation/assert.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>

#include <algorithm>
#include <optional>
#include <utility>

namespace coil::platform {

ContinuousFrames::ContinuousFrames(FrameScheduler& scheduler) noexcept
    : m_scheduler{&scheduler} {
    ++m_scheduler->m_tokens;
}

ContinuousFrames::ContinuousFrames(ContinuousFrames&& other) noexcept
    : m_scheduler{other.m_scheduler} {
    other.m_scheduler = nullptr;
}

ContinuousFrames& ContinuousFrames::operator=(ContinuousFrames&& other) noexcept {
    if (this != &other) {
        release();
        m_scheduler = other.m_scheduler;
        other.m_scheduler = nullptr;
    }
    return *this;
}

ContinuousFrames::~ContinuousFrames() {
    release();
}

void ContinuousFrames::release() noexcept {
    if (m_scheduler != nullptr) {
        --m_scheduler->m_tokens;
        m_scheduler = nullptr;
    }
}

FrameScheduler::FrameScheduler(const Clock& clock, Clock::Duration frameInterval)
    : m_clock{&clock}
    , m_interval{frameInterval} {
    COIL_EXPECTS(frameInterval > Clock::Duration::zero());
}

FrameScheduler::~FrameScheduler() {
    COIL_EXPECTS(m_tokens == 0);
}

void FrameScheduler::requestFrame() {
    m_requested = true; // Rule 2.
}

void FrameScheduler::requestNextFrame() {
    m_nextRequested = true;
}

void FrameScheduler::requestFrameAfter(Clock::Duration delay) {
    COIL_EXPECTS(delay >= Clock::Duration::zero());
    const Clock::TimePoint at = m_clock->now() + delay;
    m_wakeAt = m_wakeAt ? std::min(*m_wakeAt, at) : at;
}

ContinuousFrames FrameScheduler::requestContinuous() {
    return ContinuousFrames{*this}; // Rule 4.
}

bool FrameScheduler::isContinuous() const noexcept {
    return m_tokens > 0;
}

bool FrameScheduler::frameDue() const {
    return waitBudget() == Clock::Duration::zero(); // Rule 3.
}

Clock::TimePoint FrameScheduler::now() const {
    return m_clock->now();
}

void FrameScheduler::frameBegins() {
    if (m_wakeAt && *m_wakeAt <= m_clock->now()) {
        m_wakeAt.reset(); // This is its frame. What is asked for from here on is for a later one.
        m_requested = true;
    }
    m_rendering = true;
}

void FrameScheduler::frameRendered() {
    m_lastFrame = m_clock->now(); // Rule 5.
    m_requested = std::exchange(m_nextRequested, false);
    const bool begun = std::exchange(m_rendering, false);
    if (!begun && m_wakeAt && *m_wakeAt <= *m_lastFrame) {
        m_wakeAt.reset();
    }
}

std::optional<Clock::Duration> FrameScheduler::waitBudget() const {
    const bool wanted = m_requested || m_nextRequested || m_tokens > 0;
    if (!wanted && !m_wakeAt) {
        return std::nullopt; // Rule 6: no frame wanted.
    }
    const Clock::TimePoint now = m_clock->now();
    Clock::TimePoint at = wanted ? now : *m_wakeAt;
    if (m_lastFrame) { // Rule 1: the first frame waits for nothing.
        at = std::max(at, *m_lastFrame + m_interval);
    }
    return std::max(Clock::Duration::zero(), at - now);
}

} // namespace coil::platform
