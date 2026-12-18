#pragma once

#include "media.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <string_view>

namespace video_editor {

inline constexpr std::string_view kTitle = "Coil video editor";
inline constexpr coil::platform::WindowSize kSize{.width = 1280, .height = 820};
/// The shortest time between two frames (about 60 Hz).
inline constexpr coil::platform::Clock::Duration kFrameInterval = std::chrono::milliseconds{16};
inline constexpr float kFontSize = 14.0F;
/// The preview's resolution: frames are drawn, graded and measured at this size.
inline constexpr coil::render::SurfaceSize kPreviewSize{.width = 384, .height = 216};
/// The share of the window's height the preview and colour panel start with, and of their width
/// the preview starts with.
inline constexpr float kTopFraction = 0.6F;
inline constexpr float kPreviewFraction = 0.7F;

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

/// Opens the video editor in one resizable window (kTitle, kSize): a preview of the demo timeline
/// (demoTimeline()) at the playhead with transport buttons, a colour panel (histogram with
/// Compound and RGB modes; hue, saturation and lightness sliders; Reset), and the timeline. The
/// preview shows the topmost video clip under the playhead, graded, and the histogram measures the
/// graded frame. Playback advances the playhead by `clock`'s time and stops at the end.
///
/// What the user does is written to `log`, one line each: "playhead: 00:03:12", "playing",
/// "paused", "hue: +30°", "saturation: -25%", "lightness: +10%", "grade reset", "histogram:
/// RGB", "selected: Ocean", "moved: Ocean to 00:08:00 on V2", "imported: photo.png at 00:05:00 on
/// V1", "not imported: <why>". Text is shaped with `font`.
///
/// PNG files dropped on a video track become clips of kStillLength seconds there, placed one after
/// another from the drop point; `loadImage` reads them.
/// Runs until the user asks to close the window; returns 0, or 1 on an error (on stderr). With
/// `automation`, agents see the window as "main" (ADR-0016).
[[nodiscard]] int runVideoEditor(coil::platform::WindowSystem& windows,
                                 coil::platform::InputSource& input,
                                 const RenderingFactory& rendering,
                                 const coil::render::TextShaper& shaper, coil::render::FontId font,
                                 const coil::platform::Clock& clock, std::ostream& log,
                                 const ImageLoader& loadImage,
                                 coil::automation::AutomationService* automation = nullptr);

/// As above, drawing with `renderer` and showing each frame's capture.
[[nodiscard]] int runVideoEditor(coil::platform::WindowSystem& windows,
                                 coil::platform::InputSource& input,
                                 coil::render::RenderBackend& renderer,
                                 const coil::render::TextShaper& shaper, coil::render::FontId font,
                                 const coil::platform::Clock& clock, std::ostream& log,
                                 const ImageLoader& loadImage);

} // namespace video_editor
