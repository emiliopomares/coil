#include <coil/foundation/assert.hpp>
#include <coil/platform/clock.hpp>
#include <coil/widgets/transition.hpp>

#include <chrono>
#include <cmath>

namespace coil::widgets {

void Transition::moveTo(float value, platform::Clock::TimePoint now,
                        platform::Clock::Duration duration) {
    COIL_EXPECTS(duration >= platform::Clock::Duration::zero());
    m_from = at(now);
    m_to = value;
    m_start = now;
    m_duration = duration;
}

float Transition::at(platform::Clock::TimePoint now) const noexcept {
    if (!isMoving(now)) {
        return m_to;
    }
    if (now <= m_start) {
        return m_from;
    }
    const float left = 1.0F - (std::chrono::duration<float>(now - m_start) /
                               std::chrono::duration<float>(m_duration));
    return std::lerp(m_from, m_to, 1.0F - (left * left * left));
}

} // namespace coil::widgets
