#pragma once

#include <coil/foundation/error.hpp>
#include <coil/platform/window_system.hpp>

#include <cstdint>
#include <memory>

namespace coil::platform_sdl3 {

/// A Metal-backed view and CAMetalLayer for one window of an SDL window system created with
/// `metal`. Destroy it before its window system.
class SdlMetalContext {
public:
    struct Impl;
    /// For createMetalContext only.
    explicit SdlMetalContext(std::unique_ptr<Impl> impl) noexcept;
    ~SdlMetalContext();
    SdlMetalContext(const SdlMetalContext&) = delete;
    SdlMetalContext& operator=(const SdlMetalContext&) = delete;
    SdlMetalContext(SdlMetalContext&&) = delete;
    SdlMetalContext& operator=(SdlMetalContext&&) = delete;

    /// Returns the underlying `CAMetalLayer*` (as `void*` so C++23 callers don't need ObjC++).
    [[nodiscard]] void* metalLayer() const noexcept;
    /// Updates the layer's drawable size in physical pixels (called on window resize).
    void setDrawableSize(std::uint32_t width, std::uint32_t height) noexcept;

private:
    std::unique_ptr<Impl> m_impl;
};

/// Creates a Metal view and configures its CAMetalLayer for window `id` of `system`. Fails with
/// InvalidArgument if `system` was not created by createSdlWindowSystem with `metal`, NotFound for
/// an unknown window, and Unavailable if SDL cannot create a Metal view or layer for the window.
[[nodiscard]] Expected<std::unique_ptr<SdlMetalContext>>
createMetalContext(platform::WindowSystem& system, platform::WindowId id);

} // namespace coil::platform_sdl3
