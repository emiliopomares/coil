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

namespace coil::render_metal {

/// A `CAMetalLayer` the caller owns, which a layer target draws and presents into.
struct MetalLayerBinding {
    void* metalLayer = nullptr; // CAMetalLayer*
};

/// A GPU surface's Metal texture. The application draws into its `width` x `height` RGBA8Unorm
/// `texture` (top-left origin, row 0 at top, straight-alpha sRGB values); DrawSurface shows it.
/// `texture` is nullptr for an empty surface. Unretained; valid until resized or destroyed.
struct MetalSurface {
    void* texture = nullptr; // id<MTLTexture> (unretained, valid until resized/destroyed)
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    friend constexpr bool operator==(MetalSurface, MetalSurface) = default;
};

/// Native Apple Silicon Metal 3 2D UI renderer implementing `coil::render::RenderBackend`.
class MetalRenderBackend final : public render::RenderBackend {
public:
    struct Impl;

    /// Creates a Metal renderer on the system default `MTLDevice`. Fails with Unavailable if no
    /// Metal device is available, and with Internal if its MSL shaders or pipelines fail to build.
    /// Precondition: `glyphs` (may be null: no text) outlives the renderer.
    [[nodiscard]] static Expected<std::unique_ptr<MetalRenderBackend>>
    create(const render::FontRasterizer* glyphs = nullptr);

    /// For create() only.
    explicit MetalRenderBackend(std::unique_ptr<Impl> impl) noexcept;
    ~MetalRenderBackend() override;
    MetalRenderBackend(const MetalRenderBackend&) = delete;
    MetalRenderBackend& operator=(const MetalRenderBackend&) = delete;
    MetalRenderBackend(MetalRenderBackend&&) = delete;
    MetalRenderBackend& operator=(MetalRenderBackend&&) = delete;

    /// Returns the underlying `id<MTLDevice>` (as `void*`) so hosts (e.g. Serpent Engine's
    /// Metal 3D Viewport) can share the exact same GPU device and textures zero-copy!
    [[nodiscard]] void* device() const noexcept;
    /// Returns the underlying `id<MTLCommandQueue>` (as `void*`).
    [[nodiscard]] void* commandQueue() const noexcept;

    /// A target drawing into `binding.metalLayer` (`CAMetalLayer*`).
    [[nodiscard]] Expected<render::RenderTargetId>
    createLayerTarget(const render::RenderTargetDesc& desc, MetalLayerBinding binding);

    /// An offscreen target with its own back and front `BGRA8Unorm` shared textures.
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
    [[nodiscard]] Expected<MetalSurface> metalSurface(render::SurfaceId id) const;

private:
    std::unique_ptr<Impl> m_impl;
};

} // namespace coil::render_metal
