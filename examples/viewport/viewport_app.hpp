#pragma once

#include "orbit_camera.hpp"

#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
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
#include <string>
#include <string_view>

namespace viewport_demo {

inline constexpr std::string_view kTitle = "Coil viewport";
inline constexpr coil::platform::WindowSize kSize{.width = 1200, .height = 760};
/// The shortest time between two frames (about 60 Hz).
inline constexpr coil::platform::Clock::Duration kFrameInterval = std::chrono::milliseconds{16};
inline constexpr float kFontSize = 14.0F;
/// The share of the window's width the outliner starts with, and of the right column's height the
/// viewport starts with.
inline constexpr float kOutlinerFraction = 0.22F;
inline constexpr float kViewportFraction = 0.82F;
/// The smallest the panes may be dragged, in DIPs.
inline constexpr float kMinPanel = 120.0F;
inline constexpr float kMinStatus = 48.0F;
inline constexpr float kMinView = 160.0F;

/// Where the camera starts: looking at the origin from above the +X+Z quadrant.
[[nodiscard]] OrbitCamera homeCamera() noexcept;

/// The status bar's camera line, e.g. "yaw 45°  pitch 30°  distance 12.0  target (0.0, 0.0, 0.0)".
[[nodiscard]] std::string cameraText(const OrbitCamera& camera);

/// Draws the 3D scene into a surface of the window's renderer.
class SceneRenderer {
public:
    SceneRenderer() = default;
    virtual ~SceneRenderer() = default;
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;
    SceneRenderer(SceneRenderer&&) = delete;
    SceneRenderer& operator=(SceneRenderer&&) = delete;

    /// Draws what `camera` sees into all of `surface`, which shows a view `view` DIPs big.
    [[nodiscard]] virtual coil::foundation::Expected<void> draw(coil::render::SurfaceId surface,
                                                                const OrbitCamera& camera,
                                                                coil::foundation::Size view) = 0;
};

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

    /// The renderer the window's frames are drawn with; it must support surfaces.
    [[nodiscard]] virtual coil::render::RenderBackend& renderer() = 0;
    /// Direct presentation for the window, or nullopt to show each frame's capture.
    [[nodiscard]] virtual std::optional<coil::core::DirectPresentation> presentation() = 0;
    /// Draws the scene into the viewport's surface.
    [[nodiscard]] virtual SceneRenderer& scene() = 0;
};

/// Sets up rendering for the app's window once it is created.
using RenderingFactory = std::function<coil::foundation::Expected<std::unique_ptr<WindowRendering>>(
    coil::platform::WindowId)>;

/// Opens one resizable window (kTitle, kSize) laid out as an editor: an outliner on the left with a
/// "Reset view" button, a 3D viewport on the right, and a status bar under it showing cameraText.
/// Both dividers can be dragged. The viewport shows a surface the size of its content, which the
/// scene renderer redraws whenever the camera moves or the surface changes size; the camera is
/// driven by CameraController. Frames are rendered only when something changed, at most one per
/// kFrameInterval of `clock`. Runs until the user asks to close the window; returns 0, or 1 on an
/// error (on stderr).
[[nodiscard]] int runViewportDemo(coil::platform::WindowSystem& windows,
                                  coil::platform::InputSource& input,
                                  const RenderingFactory& rendering,
                                  const coil::render::TextShaper& shaper, coil::render::FontId font,
                                  const coil::platform::Clock& clock);

} // namespace viewport_demo
