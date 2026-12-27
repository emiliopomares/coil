#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/file_dialogs.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace coil::platform_sdl3 {

/// Options for creating the SDL3-backed window system.
struct SdlWindowSystemOptions {
    /// SDL video driver to use (e.g. "cocoa", "x11", "wayland", "windows", "offscreen").
    /// Empty: let SDL choose the platform default.
    std::string videoDriver;
    /// Windows get an OpenGL back buffer instead of a window surface (ADR-0020): draw them through
    /// createGlContext (sdl_gl_context.hpp); presentImage then fails for them.
    bool openGl = false;
    /// Windows are created hidden, for tests and offscreen GL work.
    bool hiddenWindows = false;
    /// Gamepads are opened as they are connected, and their buttons come as GamepadPressed and
    /// GamepadReleased. Where SDL cannot open its gamepad subsystem there are none.
    bool gamepads = true;
    /// Windows get a Metal-backed view instead of a window surface: draw them through
    /// createMetalContext (sdl_metal_context.hpp); presentImage then fails for them.
    bool metal = false;
    /// Windows get a Vulkan-capable surface instead of a window surface: draw them through
    /// createVulkanContext (sdl_vulkan_context.hpp); presentImage then fails for them.
    bool vulkan = false;
};

/// Creates a WindowSystem backed by SDL3. Initializes SDL's video subsystem; the returned object
/// shuts it down when destroyed. Must be called, and the result used, on the main thread.
/// Fails with Unavailable if SDL video cannot be initialized or is already initialized.
[[nodiscard]] Expected<std::unique_ptr<platform::WindowSystem>>
createSdlWindowSystem(const SdlWindowSystemOptions& options = {});

/// SDL's window id (SDL_WindowID) of a window created by an SDL window system, so callers can
/// address the window through SDL directly. Fails with InvalidArgument if `system` was not created
/// by createSdlWindowSystem, and with NotFound if `id` is not a live window.
[[nodiscard]] Expected<std::uint32_t> sdlWindowId(const platform::WindowSystem& system,
                                                  platform::WindowId id);

/// The InputSource of an SDL window system (SPEC-0026); valid as long as `system`. Fails with
/// InvalidArgument if `system` was not created by createSdlWindowSystem.
[[nodiscard]] Expected<std::reference_wrapper<platform::InputSource>>
inputSourceOf(platform::WindowSystem& system);

/// The desktop's clipboard for an SDL window system; valid as long as `system`. Fails with
/// InvalidArgument if `system` was not created by createSdlWindowSystem.
[[nodiscard]] Expected<std::reference_wrapper<platform::Clipboard>>
clipboardOf(platform::WindowSystem& system);

/// The operating system's menu bar for an SDL window system (ADR-0021); valid as long as `system`,
/// which takes the menus away with it. Fails with InvalidArgument if `system` was not created by
/// createSdlWindowSystem, and with Unavailable where there is none: anywhere but macOS, and there
/// with a video driver other than "cocoa".
[[nodiscard]] Expected<std::reference_wrapper<platform::MenuBar>>
menuBarOf(platform::WindowSystem& system);

/// The operating system's file dialogs for an SDL window system (ADR-0021); valid as long as
/// `system`. Fails with InvalidArgument if `system` was not created by createSdlWindowSystem.
[[nodiscard]] Expected<std::reference_wrapper<platform::FileDialogs>>
fileDialogsOf(platform::WindowSystem& system);

} // namespace coil::platform_sdl3
