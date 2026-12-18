#pragma once

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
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

/// How the app draws into its window. Made once the window exists, since a GPU renderer needs the
/// window's context; destroyed before the window.
class WindowRendering {
public:
    WindowRendering() = default;
    virtual ~WindowRendering() = default;
    WindowRendering(const WindowRendering&) = delete;
    WindowRendering& operator=(const WindowRendering&) = delete;
    WindowRendering(WindowRendering&&) = delete;
    WindowRendering& operator=(WindowRendering&&) = delete;

    /// The renderer the window's frames are drawn with.
    [[nodiscard]] virtual coil::render::RenderBackend& renderer() = 0;
    /// Direct presentation for the window (e.g. a GL window's default framebuffer and buffer
    /// swap), or nullopt to show each frame's capture with presentImage.
    [[nodiscard]] virtual std::optional<coil::core::DirectPresentation> presentation() = 0;
};

/// Sets up rendering for the app's window once it is created.
using RenderingFactory = std::function<coil::foundation::Expected<std::unique_ptr<WindowRendering>>(
    coil::platform::WindowId)>;

/// Opens one resizable window (kTitle, kSize) with a "Click me" button at its centre and a label
/// below it reading counterText(clicks). Each click (pointer, or Tab then Enter) increments the
/// count, updates the label and writes counterText to `log` on its own line. Frames are rendered
/// only when something changed, at most one per kFrameInterval of `clock`. Text is shaped with
/// `font`. Rendering is set up by `rendering` for the new window. Runs until the user asks to close
/// the window; returns 0, or 1 on an error (on stderr). With `automation`, agents see the window
/// as "main" (ADR-0016).
[[nodiscard]] int runClickMe(coil::platform::WindowSystem& windows,
                             coil::platform::InputSource& input, const RenderingFactory& rendering,
                             const coil::render::TextShaper& shaper, coil::render::FontId font,
                             const coil::platform::Clock& clock, std::ostream& log,
                             coil::automation::AutomationService* automation = nullptr);

/// As above, drawing with `renderer` and showing each frame's capture.
[[nodiscard]] int runClickMe(coil::platform::WindowSystem& windows,
                             coil::platform::InputSource& input,
                             coil::render::RenderBackend& renderer,
                             const coil::render::TextShaper& shaper, coil::render::FontId font,
                             const coil::platform::Clock& clock, std::ostream& log);

} // namespace click_me
