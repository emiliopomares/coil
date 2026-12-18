#pragma once

#include "event_log.hpp"
#include "orbit_camera.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace viewport_demo {

inline constexpr std::string_view kTitle = "Coil viewport";
inline constexpr coil::platform::WindowSize kSize{.width = 1280, .height = 900};
/// The shortest time between two frames (about 60 Hz).
inline constexpr coil::platform::Clock::Duration kFrameInterval = std::chrono::milliseconds{16};
inline constexpr float kFontSize = 14.0F;
/// The share of the window's width the outliner starts with, and of the right column's height the
/// viewport starts with.
inline constexpr float kOutlinerFraction = 0.22F;
/// The outliner's share of that height; the details of the selected object get the rest.
inline constexpr float kOutlinerHeight = 0.6F;
inline constexpr float kViewportFraction = 0.82F;
/// The share of the window's height the editor (outliner, viewport, status bar) starts with, above
/// the content browser, and of the browser's width its folder pane starts with.
inline constexpr float kEditorFraction = 0.64F;
inline constexpr float kFolderFraction = 0.2F;
/// The smallest the panes may be dragged, in DIPs.
inline constexpr float kMinPanel = 120.0F;
inline constexpr float kMinStatus = 48.0F;
inline constexpr float kMinView = 160.0F;
inline constexpr float kMinBrowser = 120.0F;
/// The bottom panel's tabs, in order.
inline constexpr std::array<std::string_view, 2> kPanelNames{"File explorer", "Console log"};
/// The main panel's tabs (right of the outliner, above the status bar), in order.
inline constexpr std::array<std::string_view, 2> kMainPanelNames{"3D viewport", "Node editor"};
/// The share of the node editor's width the canvas takes; the palette has the rest.
inline constexpr float kNodeCanvasFraction = 0.8F;
/// The title of a window a tab was torn off into.
inline constexpr std::string_view kFloatingTitle = "Coil viewport panel";
/// The alert shown when a content file is dropped on the viewport.
inline constexpr std::string_view kDropTitle = "Dropped on the viewport";

/// What the content browser shows: the folder it starts in (and never leaves) and the card icons,
/// at any size (they are scaled to the cards).
struct ContentSetup {
    std::filesystem::path root;
    coil::Image textureIcon;
    coil::Image fbxIcon;
};

/// Decodes an image file, e.g. coil::image_spng::loadPngFile.
using ImageLoader = coil::foundation::Expected<coil::Image> (*)(const std::filesystem::path&);

/// The icon files in the assets folder.
inline constexpr std::string_view kTextureIconFile = "Texture_content.png";
inline constexpr std::string_view kFbxIconFile = "FBX_content.png";

/// The content setup for folder `root`, with the icons kTextureIconFile and kFbxIconFile of folder
/// `assets` decoded by `load`. Fails with the loader's error.
[[nodiscard]] coil::foundation::Expected<ContentSetup>
loadContentSetup(std::string_view root, std::string_view assets, ImageLoader load);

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

    /// Makes this window's renderer the one GPU calls go to (e.g. its GL context current), before
    /// it draws or its surfaces change. Default: nothing to do.
    [[nodiscard]] virtual coil::foundation::Expected<void> makeCurrent() { return {}; }
};

/// Sets up rendering for one of the app's windows once it is created.
using RenderingFactory = std::function<coil::foundation::Expected<std::unique_ptr<WindowRendering>>(
    coil::platform::WindowId)>;

/// Opens one resizable window (kTitle, kSize) laid out as an editor: an outliner on the left with a
/// "Reset view" button, on the right a main panel of tabs (kMainPanelNames): a 3D viewport and a
/// node editor (a canvas of Source, Add and Result nodes, wired outlet to inlet, fed by dragging
/// from a palette on its right; see NodeCanvas), and a status bar under it showing cameraText;
/// under all three, a bottom panel of tabs (kPanelNames): a content browser of `content`'s folders
/// (see ContentBrowser) and a console listing every event the app receives (window events, input,
/// and what the app does with them: folders opened, drops, alerts, tab changes, node graph
/// changes), each line also given to `echo` if set (e.g. to print it). The tabs are dockable
/// (SPEC-0053): dragged along a bar they reorder, onto the other bar they move there, and out of
/// every window they open in a window of their own (kFloatingTitle, drawn by a renderer from
/// `rendering`); dragged back onto a bar they dock again, and closing such a window docks its tabs
/// back where they started. A right click opens a context menu: on a tab, Close, Float in new
/// window and Dock all here (all tabs into that stack), plus Reopen for each closed tab; on the
/// node canvas, an Add item per node kind, Select all and Frame all; on a node, Duplicate,
/// Disconnect wires and Delete for the selection; on a content card, Open in viewport (as a drop
/// does), Copy path and Show details (both to the console: there is no clipboard yet). Every
/// divider can be dragged. A content card dropped on the viewport
/// (when both are in one window) opens an alert (kDropTitle) with the file's absolute path, closed
/// with OK or Escape. The viewport shows a surface of its window's renderer the size of its
/// content, which the scene renderer redraws whenever the camera moves or the surface changes
/// size; the camera is driven by CameraController. Frames are rendered only when something
/// changed, at most one per kFrameInterval of `clock`. Runs until the user asks to close the main
/// window; returns 0, or 1 on an error (on stderr). With `automation`, agents see the main window
/// as "main" (ADR-0016); torn-off windows are not shown to them yet.
[[nodiscard]] int runViewportDemo(coil::platform::WindowSystem& windows,
                                  coil::platform::InputSource& input,
                                  const RenderingFactory& rendering,
                                  const coil::render::TextShaper& shaper, coil::render::FontId font,
                                  const coil::platform::Clock& clock, const ContentSetup& content,
                                  const LogEcho& echo = {},
                                  coil::automation::AutomationService* automation = nullptr);

} // namespace viewport_demo
