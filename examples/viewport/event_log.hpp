#pragma once

#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>

#include <cstddef>
#include <deque>
#include <functional>
#include <string>
#include <string_view>

namespace viewport_demo {

/// The most lines an event log keeps; older ones are dropped.
inline constexpr std::size_t kLogCapacity = 1000;

/// One line of an event log.
struct LogLine {
    /// Since the log was created.
    coil::platform::Clock::Duration at{};
    std::string text;
    /// Consecutive events with the same non-empty merge key share one line (the latest text).
    std::string mergeKey;
    /// How many events the line stands for.
    std::size_t count = 1;

    /// "   12.345  <text>", plus "  (x<count>)" when the line stands for more than one event.
    [[nodiscard]] std::string display() const;
};

/// Writes a log line somewhere else as well, e.g. to stdout.
using LogEcho = std::function<void(std::string_view)>;

/// Every event the app receives, as text lines with the time they came in: the newest kept
/// lines up to a capacity. A listener (the console view) hears each change; an echo gets each
/// event's display line. UI thread only.
class EventLog {
public:
    /// Called after a line is added (`replacedLast` false) or the last line is updated with a
    /// merged event (`replacedLast` true).
    using Listener = std::function<void(const LogLine& line, bool replacedLast)>;

    /// Times lines from `clock`'s now; keeps at most `capacity` (>= 1) lines. Borrows `clock`.
    explicit EventLog(const coil::platform::Clock& clock, std::size_t capacity = kLogCapacity);

    /// Logs `text`. With a non-empty `mergeKey` equal to the last line's, updates that line (its
    /// text and time, count + 1) instead of adding one.
    void add(std::string text, std::string_view mergeKey = {});

    [[nodiscard]] const std::deque<LogLine>& lines() const noexcept { return m_lines; }

    [[nodiscard]] std::size_t capacity() const noexcept { return m_capacity; }

    /// Replaces the listener; an empty function removes it.
    void setListener(Listener listener);

    /// Replaces the echo; an empty function removes it.
    void setEcho(LogEcho echo);

private:
    const coil::platform::Clock* m_clock;
    coil::platform::Clock::TimePoint m_start;
    std::size_t m_capacity;
    std::deque<LogLine> m_lines;
    Listener m_listener;
    LogEcho m_echo;
};

/// What an event log says about a window event, e.g. "window resized to 1280 x 900".
[[nodiscard]] std::string describe(const coil::platform::WindowEvent& event);

/// What an event log says about raw input, e.g. "pointer 1 pressed Primary at (12, 40)".
[[nodiscard]] std::string describe(const coil::platform::RawInputEvent& event);

/// The merge key of raw input: "pointer moved" for pointer moves (they come in floods), none for
/// the rest.
[[nodiscard]] std::string_view mergeKey(const coil::platform::RawInputEvent& event) noexcept;

/// A key's name, e.g. "A", "Digit1", "F5", "Escape".
[[nodiscard]] std::string_view keyName(coil::platform::Key key) noexcept;

} // namespace viewport_demo
