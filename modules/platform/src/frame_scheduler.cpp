#include <coil/foundation/assert.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>

#include <algorithm>
#include <optional>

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

ContinuousFrames FrameScheduler::requestContinuous() {
    return ContinuousFrames{*this}; // Rule 4.
}

bool FrameScheduler::isContinuous() const noexcept {
    return m_tokens > 0;
}

bool FrameScheduler::frameDue() const {
    return waitBudget() == Clock::Duration::zero(); // Rule 3.
}

void FrameScheduler::frameRendered() {
    m_lastFrame = m_clock->now(); // Rule 5.
    m_requested = false;
}

std::optional<Clock::Duration> FrameScheduler::waitBudget() const {
    if (!m_requested && m_tokens == 0) {
        return std::nullopt; // Rule 6: no frame wanted.
    }
    if (!m_lastFrame.has_value()) {
        return Clock::Duration::zero(); // Rule 1: nothing rendered yet.
    }
    return std::max(Clock::Duration::zero(), *m_lastFrame + m_interval - m_clock->now());
}

} // namespace coil::platform
