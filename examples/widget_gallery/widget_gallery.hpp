#pragma once

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace widget_gallery {

inline constexpr std::string_view kTitle = "Coil widget gallery";
inline constexpr coil::platform::WindowSize kSize{.width = 720, .height = 880};
/// The shortest time between two frames (about 60 Hz).
inline constexpr coil::platform::Clock::Duration kFrameInterval = std::chrono::milliseconds{16};
inline constexpr float kUiFontSize = 13.0F;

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

/// What the app runs on. Borrowed: everything must outlive runWidgetGallery.
struct AppServices {
    coil::platform::WindowSystem* windows = nullptr;
    coil::platform::InputSource* input = nullptr;
    coil::platform::Clipboard* clipboard = nullptr;
    const coil::render::TextShaper* shaper = nullptr;
    coil::render::FontId font;
    const coil::platform::Clock* clock = nullptr;
    /// Agents' access to the window (ADR-0016), or none.
    coil::automation::AutomationService* automation = nullptr;
};

/// Opens one resizable window (kTitle, kSize) with the library's value widgets, each beside its
/// name, over a line that tells what the last one reported. Runs until the user closes the window;
/// returns 0, or 1 on an error (on stderr). Precondition: every pointer in `services` is set.
[[nodiscard]] int runWidgetGallery(const AppServices& services, const RenderingFactory& rendering);

} // namespace widget_gallery
