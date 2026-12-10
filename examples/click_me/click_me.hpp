#pragma once

#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <chrono>
#include <ostream>
#include <string>
#include <string_view>

namespace click_me {

inline constexpr std::string_view kTitle = "Coil click me";
inline constexpr coil::platform::WindowSize kSize{.width = 480, .height = 320};
/// The shortest time between two frames (about 60 Hz).
inline constexpr coil::platform::Clock::Duration kFrameInterval = std::chrono::milliseconds{16};
inline constexpr float kFontSize = 16.0F;
/// The window's fill (opaque, sRGB #1E1E24, as in boxes).
inline constexpr coil::render::Color kBackground = coil::render::Color::fromHex(0x1E1E24FFU);
inline constexpr coil::render::Color kText = coil::render::Color::fromHex(0xF5F5F5FFU);
/// How far below the window's centre the counter's line is centred, in DIPs.
inline constexpr float kCounterOffset = 48.0F;

/// The counter's text after `clicks` clicks: "Clicked N times".
[[nodiscard]] std::string counterText(int clicks);

/// Opens one resizable window (kTitle, kSize) with a "Click me" button at its centre and a label
/// below it reading counterText(clicks). Each click (pointer, or Tab then Enter) increments the
/// count, updates the label and writes counterText to `log` on its own line. Frames are rendered
/// only when something changed, at most one per kFrameInterval of `clock`. Text is shaped with
/// `font`. Runs until the user asks to close the window; returns 0, or 1 on an error (on stderr).
[[nodiscard]] int runClickMe(coil::platform::WindowSystem& windows,
                             coil::platform::InputSource& input,
                             coil::render::RenderBackend& renderer,
                             const coil::render::TextShaper& shaper, coil::render::FontId font,
                             const coil::platform::Clock& clock, std::ostream& log);

} // namespace click_me
