#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coil::platform_sdl3 {

/// A Vulkan surface helper for one window of an SDL window system created with `vulkan`.
/// Destroy it before its window and window system.
class SdlVulkanContext {
public:
    struct Impl;
    /// For createVulkanContext only.
    explicit SdlVulkanContext(std::unique_ptr<Impl> impl) noexcept;
    ~SdlVulkanContext();
    SdlVulkanContext(const SdlVulkanContext&) = delete;
    SdlVulkanContext& operator=(const SdlVulkanContext&) = delete;
    SdlVulkanContext(SdlVulkanContext&&) = delete;
    SdlVulkanContext& operator=(SdlVulkanContext&&) = delete;

    /// Returns `PFN_vkGetInstanceProcAddr` (as `void*` so callers don't need Vulkan headers).
    [[nodiscard]] static void* vkGetInstanceProcAddr() noexcept;
    /// Returns the Vulkan instance extensions required by SDL for surface creation.
    [[nodiscard]] std::vector<std::string> requiredInstanceExtensions() const;
    /// Creates a `VkSurfaceKHR` (returned as `std::uint64_t`) for `vkInstance` (`VkInstance`).
    [[nodiscard]] Expected<std::uint64_t> createSurface(void* vkInstance) const;
    /// Destroys a `VkSurfaceKHR` previously created for `vkInstance`.
    void destroySurface(void* vkInstance, std::uint64_t vkSurface) const noexcept;
    /// Returns the window's drawable size in physical pixels.
    [[nodiscard]] Size drawableSize() const noexcept;

private:
    std::unique_ptr<Impl> m_impl;
};

/// Creates a Vulkan context for window `id` of `system` and ensures SDL's Vulkan loader is ready.
/// Fails with InvalidArgument if `system` was not created by createSdlWindowSystem with `vulkan`,
/// NotFound for an unknown window, and Unavailable if no Vulkan loader is available.
[[nodiscard]] Expected<std::unique_ptr<SdlVulkanContext>>
createVulkanContext(platform::WindowSystem& system, platform::WindowId id);

} // namespace coil::platform_sdl3
