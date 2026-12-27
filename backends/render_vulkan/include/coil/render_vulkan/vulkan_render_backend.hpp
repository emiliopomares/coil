#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/tasks/async_result.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coil::render_vulkan {

/// Creation parameters for `VulkanRenderBackend` (zero `<vulkan/vulkan.h>` dependency).
struct VulkanCreateInfo {
    void* vkGetInstanceProcAddr = nullptr;
    std::vector<std::string> requiredInstanceExtensions;
    std::uint64_t surfaceForPresentCheck = 0;
};

/// A caller-owned `VkSurfaceKHR` (encoded as `uint64_t`) that a swapchain target presents into.
struct VulkanSwapchainBinding {
    std::uint64_t vkSurface = 0;
};

/// A GPU surface's Vulkan image. The application draws into `image` / `imageView`
/// (`VK_FORMAT_R8G8B8A8_UNORM`, top-left origin) and transitions it back to
/// `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL` before Coil samples it in `DrawSurface`.
/// Unretained; valid until resized or destroyed.
struct VulkanSurface {
    std::uint64_t image = 0;
    std::uint64_t imageView = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t vkFormat = 37; // VK_FORMAT_R8G8B8A8_UNORM

    friend constexpr bool operator==(VulkanSurface, VulkanSurface) = default;
};

/// Native Vulkan 2D UI renderer implementing `coil::render::RenderBackend` with zero static
/// link-time dependency on `vulkan-1.lib`.
class VulkanRenderBackend final : public render::RenderBackend {
public:
    struct Impl;

    /// Creates a Vulkan renderer using `info.vkGetInstanceProcAddr`. Fails with InvalidArgument if
    /// `vkGetInstanceProcAddr` is null, Unavailable if no suitable Vulkan device is found, and
    /// Internal if Vulkan object or pipeline creation fails.
    /// Precondition: `glyphs` (may be null: no text) outlives the renderer.
    [[nodiscard]] static Expected<std::unique_ptr<VulkanRenderBackend>>
    create(const VulkanCreateInfo& info, const render::FontRasterizer* glyphs = nullptr);

    /// For create() only.
    explicit VulkanRenderBackend(std::unique_ptr<Impl> impl) noexcept;
    ~VulkanRenderBackend() override;
    VulkanRenderBackend(const VulkanRenderBackend&) = delete;
    VulkanRenderBackend& operator=(const VulkanRenderBackend&) = delete;
    VulkanRenderBackend(VulkanRenderBackend&&) = delete;
    VulkanRenderBackend& operator=(VulkanRenderBackend&&) = delete;

    /// Interop accessors so hosts (e.g. Serpent Editor's VulkanViewportRenderer) can share the
    /// exact same `VkInstance`, `VkPhysicalDevice`, `VkDevice`, and `VkQueue` zero-copy.
    [[nodiscard]] void* vkGetInstanceProcAddr() const noexcept;
    [[nodiscard]] void* instance() const noexcept;
    [[nodiscard]] void* physicalDevice() const noexcept;
    [[nodiscard]] void* device() const noexcept;
    [[nodiscard]] void* graphicsQueue() const noexcept;
    [[nodiscard]] std::uint32_t graphicsQueueFamily() const noexcept;

    /// A target drawing and presenting into `binding.vkSurface` (`VkSurfaceKHR`).
    [[nodiscard]] Expected<render::RenderTargetId>
    createSwapchainTarget(const render::RenderTargetDesc& desc, VulkanSwapchainBinding binding);

    /// An offscreen target with its own double-buffered `VK_FORMAT_B8G8R8A8_UNORM` images.
    [[nodiscard]] Expected<render::RenderTargetId>
    createTarget(const render::RenderTargetDesc& desc) override;
    [[nodiscard]] Expected<void> destroyTarget(render::RenderTargetId id) override;
    [[nodiscard]] Expected<void> resizeTarget(render::RenderTargetId id,
                                              const render::RenderTargetDesc& desc) override;
    [[nodiscard]] Expected<void> submit(render::RenderTargetId id,
                                        const render::DrawList& frame) override;
    [[nodiscard]] Expected<void> present(render::RenderTargetId id) override;
    [[nodiscard]] tasks::AsyncResult<render::CapturedFrame>
    capture(render::RenderTargetId id, std::optional<Rect> region) override;

    [[nodiscard]] Expected<render::SurfaceId> createSurface(render::SurfaceSize size) override;
    [[nodiscard]] Expected<void> resizeSurface(render::SurfaceId id,
                                               render::SurfaceSize size) override;
    [[nodiscard]] Expected<void> destroySurface(render::SurfaceId id) override;
    [[nodiscard]] Expected<void> writeSurface(render::SurfaceId id, const Image& image) override;
    [[nodiscard]] Expected<VulkanSurface> vulkanSurface(render::SurfaceId id) const;

private:
    std::unique_ptr<Impl> m_impl;
};

} // namespace coil::render_vulkan
