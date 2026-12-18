#include "event_log.hpp"

#include <coil/foundation/assert.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <format>
#include <iterator>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace viewport_demo {

namespace {

using coil::platform::Key;
using coil::platform::KeyModifiers;
using coil::platform::PointerButton;

// In Key's order.
constexpr auto kKeyNames = std::to_array<std::string_view>(
    {"A",      "B",       "C",      "D",      "E",      "F",         "G",        "H",      "I",
     "J",      "K",       "L",      "M",      "N",      "O",         "P",        "Q",      "R",
     "S",      "T",       "U",      "V",      "W",      "X",         "Y",        "Z",      "Digit0",
     "Digit1", "Digit2",  "Digit3", "Digit4", "Digit5", "Digit6",    "Digit7",   "Digit8", "Digit9",
     "F1",     "F2",      "F3",     "F4",     "F5",     "F6",        "F7",       "F8",     "F9",
     "F10",    "F11",     "F12",    "Enter",  "Escape", "Backspace", "Tab",      "Space",  "Left",
     "Right",  "Up",      "Down",   "Home",   "End",    "PageUp",    "PageDown", "Insert", "Delete",
     "Shift",  "Control", "Alt",    "Super"});
static_assert(kKeyNames.size() == static_cast<std::size_t>(Key::Super) + 1);

[[nodiscard]] std::string_view buttonName(PointerButton button) noexcept {
    switch (button) {
    case PointerButton::Primary:
        return "Primary";
    case PointerButton::Secondary:
        return "Secondary";
    case PointerButton::Middle:
        return "Middle";
    case PointerButton::Back:
        return "Back";
    case PointerButton::Forward:
        return "Forward";
    }
    return "?";
}

/// " +Shift+Control" for the modifiers held, or nothing.
[[nodiscard]] std::string modifiersText(KeyModifiers modifiers) {
    std::string text;
    const std::array held{std::pair{modifiers.shift, "Shift"},
                          std::pair{modifiers.control, "Control"}, std::pair{modifiers.alt, "Alt"},
                          std::pair{modifiers.super, "Super"}};
    for (const auto& [down, name] : held) {
        if (down) {
            text += std::format(" +{}", name);
        }
    }
    return text;
}

} // namespace

std::string LogLine::display() const {
    const double seconds = std::chrono::duration<double>(at).count();
    if (count > 1) {
        return std::format("{:9.3f}  {}  (x{})", seconds, text, count);
    }
    return std::format("{:9.3f}  {}", seconds, text);
}

EventLog::EventLog(const coil::platform::Clock& clock, std::size_t capacity)
    : m_clock{&clock}
    , m_start{clock.now()}
    , m_capacity{capacity} {
    COIL_EXPECTS(capacity >= 1);
}

void EventLog::add(std::string text, std::string_view mergeKey) {
    const coil::platform::Clock::Duration at = m_clock->now() - m_start;
    const bool merge = !mergeKey.empty() && !m_lines.empty() && m_lines.back().mergeKey == mergeKey;
    if (merge) {
        LogLine& last = m_lines.back();
        last.at = at;
        last.text = std::move(text);
        ++last.count;
    } else {
        m_lines.push_back(
            LogLine{.at = at, .text = std::move(text), .mergeKey = std::string{mergeKey}});
        if (m_lines.size() > m_capacity) {
            m_lines.pop_front();
        }
    }
    const LogLine& line = m_lines.back();
    if (m_echo) {
        // Each event, not the merged line: the echo is a plain record of what came in.
        m_echo(LogLine{.at = line.at, .text = line.text}.display());
    }
    if (m_listener) {
        m_listener(line, merge);
    }
}

void EventLog::setListener(Listener listener) {
    m_listener = std::move(listener);
}

void EventLog::setEcho(LogEcho echo) {
    m_echo = std::move(echo);
}

std::string describe(const coil::platform::WindowEvent& event) {
    return std::visit(
        [](const auto& alternative) -> std::string {
            using T = std::remove_cvref_t<decltype(alternative)>;
            if constexpr (std::is_same_v<T, coil::platform::CloseRequested>) {
                return "window close requested";
            } else if constexpr (std::is_same_v<T, coil::platform::Resized>) {
                return std::format("window resized to {} x {}", alternative.size.width,
                                   alternative.size.height);
            } else {
                return std::format("window scale changed to {:.2f}", alternative.scale);
            }
        },
        event);
}

std::string describe(const coil::platform::RawInputEvent& event) {
    return std::visit(
        [](const auto& input) -> std::string {
            using T = std::remove_cvref_t<decltype(input)>;
            if constexpr (std::is_same_v<T, coil::platform::PointerMoved>) {
                return std::format("pointer {} moved to ({:.0f}, {:.0f})", input.pointer.value,
                                   input.position.x, input.position.y);
            } else if constexpr (std::is_same_v<T, coil::platform::PointerPressed>) {
                return std::format("pointer {} pressed {} at ({:.0f}, {:.0f}){}",
                                   input.pointer.value, buttonName(input.button), input.position.x,
                                   input.position.y, modifiersText(input.modifiers));
            } else if constexpr (std::is_same_v<T, coil::platform::PointerReleased>) {
                return std::format("pointer {} released {} at ({:.0f}, {:.0f})",
                                   input.pointer.value, buttonName(input.button), input.position.x,
                                   input.position.y);
            } else if constexpr (std::is_same_v<T, coil::platform::PointerScrolled>) {
                return std::format("pointer {} scrolled ({:.2f}, {:.2f}) at ({:.0f}, {:.0f})",
                                   input.pointer.value, input.deltaX, input.deltaY,
                                   input.position.x, input.position.y);
            } else if constexpr (std::is_same_v<T, coil::platform::KeyPressed>) {
                return std::format("key pressed {}{}{}", keyName(input.key),
                                   modifiersText(input.modifiers), input.repeat ? " (repeat)" : "");
            } else if constexpr (std::is_same_v<T, coil::platform::KeyReleased>) {
                return std::format("key released {}{}", keyName(input.key),
                                   modifiersText(input.modifiers));
            } else if constexpr (std::is_same_v<T, coil::platform::TextEntered>) {
                return std::format("text entered \"{}\"", input.text);
            } else if constexpr (std::is_same_v<T, coil::platform::TextComposing>) {
                return std::format("text composing \"{}\"", input.text);
            } else if constexpr (std::is_same_v<T, coil::platform::GamepadPressed>) {
                return std::format("gamepad {} pressed button {}", input.gamepad.value,
                                   std::to_underlying(input.button));
            } else if constexpr (std::is_same_v<T, coil::platform::GamepadReleased>) {
                return std::format("gamepad {} released button {}", input.gamepad.value,
                                   std::to_underlying(input.button));
            } else {
                return std::format("{} file{} dropped at ({:.0f}, {:.0f})", input.paths.size(),
                                   input.paths.size() == 1 ? "" : "s", input.position.x,
                                   input.position.y);
            }
        },
        event);
}

std::string_view mergeKey(const coil::platform::RawInputEvent& event) noexcept {
    return std::holds_alternative<coil::platform::PointerMoved>(event) ? "pointer moved"
                                                                       : std::string_view{};
}

std::string_view keyName(Key key) noexcept {
    const auto index = static_cast<std::size_t>(key);
    return index < kKeyNames.size()
               ? *std::next(kKeyNames.begin(), static_cast<std::ptrdiff_t>(index))
               : std::string_view{"?"};
}

} // namespace viewport_demo
