#pragma once

#include "editor.hpp"
#include "file_commands.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/tasks/task_scheduler.hpp>
#include <coil/tasks/ui_task_queue.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>

namespace material_editor {

inline constexpr std::string_view kTitle = "Coil material editor";
inline constexpr coil::platform::WindowSize kSize{.width = 1360, .height = 860};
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

/// What the app runs on. Borrowed: everything must outlive runMaterialEditor.
struct AppServices {
    coil::platform::WindowSystem* windows = nullptr;
    coil::platform::InputSource* input = nullptr;
    const coil::render::TextShaper* shaper = nullptr;
    coil::render::FontId font;
    const coil::platform::Clock* clock = nullptr;
    std::ostream* log = nullptr; ///< Gets a line for each thing the user does.
    ImageLoader loadImage;
    FileAccess files;
    /// Other threads post here what they have for the UI; the app runs it. Posting must wake
    /// `windows`.
    coil::tasks::UiTaskQueue* ui = nullptr;
    /// Runs slow work. It must be gone, or done, before `ui` is.
    coil::tasks::TaskScheduler* background = nullptr;
    std::string_view assets;                        ///< The folder of the example's own PNG files.
    coil::platform::FileDialogs* dialogs = nullptr; ///< None: files cannot be chosen.
    /// None: the menus are in a bar inside the window.
    coil::platform::MenuBar* menuBar = nullptr;
    /// Agents' access to the window, as "main" (ADR-0016); none by default.
    coil::automation::AutomationService* automation = nullptr;
};

/// Opens the material editor in one resizable window (kTitle, kSize) with the sample material:
/// a tool bar, the canvas and a status bar, with the platform's menu bar and file dialogs where
/// there are any. Runs until the user closes the window, which asks first if there are changes to
/// save; returns 0, or 1 on an error (on stderr). Precondition: every pointer in `services` is set,
/// except those that say otherwise.
[[nodiscard]] int runMaterialEditor(const AppServices& services, const RenderingFactory& rendering);

/// As above, drawing with `renderer` and showing each frame's capture.
[[nodiscard]] int runMaterialEditor(const AppServices& services,
                                    coil::render::RenderBackend& renderer);

} // namespace material_editor
