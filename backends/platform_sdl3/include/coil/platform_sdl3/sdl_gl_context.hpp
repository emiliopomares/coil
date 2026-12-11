#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/window_system.hpp>

#include <memory>

namespace coil::platform_sdl3 {

/// An OpenGL 4.1 Core context of one window of an SDL window system created with `openGl`
/// (ADR-0020 decision 6). Created current on the calling (UI) thread, with vsync on where SDL
/// supports it. Destroy it before its window system.
class SdlGlContext {
public:
    /// A GL entry point as SDL returns it; callers cast it to the function's real type.
    using Proc = void (*)();

    struct Impl;
    /// For createGlContext only.
    explicit SdlGlContext(std::unique_ptr<Impl> impl) noexcept;
    ~SdlGlContext();
    SdlGlContext(const SdlGlContext&) = delete;
    SdlGlContext& operator=(const SdlGlContext&) = delete;
    SdlGlContext(SdlGlContext&&) = delete;
    SdlGlContext& operator=(SdlGlContext&&) = delete;

    /// Makes this context current on the calling thread. Fails with NotFound once the window is
    /// destroyed.
    [[nodiscard]] Expected<void> makeCurrent();
    /// Shows the window's back buffer. Fails with NotFound once the window is destroyed.
    [[nodiscard]] Expected<void> swapBuffers();
    /// The address of GL function `name` in the current context, or nullptr.
    [[nodiscard]] static Proc procAddress(const char* name) noexcept;

private:
    std::unique_ptr<Impl> m_impl;
};

/// Creates a GL context for window `id` of `system` and makes it current. Fails with
/// InvalidArgument if `system` was not created by createSdlWindowSystem with `openGl`, NotFound for
/// an unknown window, and Unavailable if the driver cannot create a GL 4.1 Core context.
[[nodiscard]] Expected<std::unique_ptr<SdlGlContext>>
createGlContext(platform::WindowSystem& system, platform::WindowId id);

} // namespace coil::platform_sdl3
