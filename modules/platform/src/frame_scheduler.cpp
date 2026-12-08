#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>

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

// Red stubs (SPEC-0047): the scheduler decides nothing and checks no precondition.

FrameScheduler::FrameScheduler(const Clock& clock, Clock::Duration frameInterval)
    : m_clock{&clock}
    , m_interval{frameInterval} {}

FrameScheduler::~FrameScheduler() {
    static_cast<void>(m_tokens);
}

void FrameScheduler::requestFrame() {
    static_cast<void>(m_requested);
}

ContinuousFrames FrameScheduler::requestContinuous() {
    return ContinuousFrames{*this};
}

bool FrameScheduler::isContinuous() const noexcept {
    static_cast<void>(m_tokens);
    return false;
}

bool FrameScheduler::frameDue() const {
    static_cast<void>(m_clock);
    static_cast<void>(m_interval);
    return false;
}

void FrameScheduler::frameRendered() {
    static_cast<void>(m_lastFrame);
}

std::optional<Clock::Duration> FrameScheduler::waitBudget() const {
    static_cast<void>(m_lastFrame);
    return std::nullopt;
}

} // namespace coil::platform
