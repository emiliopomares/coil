#pragma once

#include <coil/platform/clock.hpp>

namespace coil::widgets {

/// A number that goes to its next value over some time, fast at first and slower towards the end.
/// Ask it for its value in each frame; while it moves, ask for the next one with
/// Widget::requestNextFrame. A plain value.
class Transition {
public:
    explicit Transition(float value = 0.0F) noexcept
        : m_from{value}
        , m_to{value} {}

    /// Is at `value` from now on.
    void jumpTo(float value) noexcept { *this = Transition{value}; }

    /// Goes to `value` from where it is at `now`. Precondition: `duration` >= 0.
    void moveTo(float value, platform::Clock::TimePoint now, platform::Clock::Duration duration);

    [[nodiscard]] float at(platform::Clock::TimePoint now) const noexcept;

    [[nodiscard]] bool isMoving(platform::Clock::TimePoint now) const noexcept {
        return now < m_start + m_duration;
    }

    /// Where it goes, or stays.
    [[nodiscard]] float target() const noexcept { return m_to; }

private:
    float m_from;
    float m_to;
    platform::Clock::TimePoint m_start;
    platform::Clock::Duration m_duration{};
};

} // namespace coil::widgets
