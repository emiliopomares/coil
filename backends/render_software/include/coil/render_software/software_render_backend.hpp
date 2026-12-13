#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/image.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/tasks/async_result.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>

namespace coil::render_software {

namespace detail {
class GlyphCache;
} // namespace detail

/// Default glyph cache budget: 8 MiB of glyph coverage (SPEC-0033 rule 6).
inline constexpr std::size_t kDefaultGlyphCacheBytes = std::size_t{8} * 1024 * 1024;

/// CPU rasterizer (ADR-0009 Amendment 1, ADR-0017): deterministic, with no OS or GPU dependency.
/// Each target has a back buffer, drawn by submit(), and a front buffer, updated by present().
class SoftwareRenderBackend final : public render::RenderBackend {
public:
    /// A renderer without text: frames with glyph runs fail to submit (SPEC-0033 rule 8).
    SoftwareRenderBackend();
    /// A renderer that draws glyph runs with `glyphs`, caching up to `glyphCacheBytes` of glyph
    /// coverage (SPEC-0033). Precondition: `glyphs` outlives the renderer.
    explicit SoftwareRenderBackend(const render::FontRasterizer& glyphs,
                                   std::size_t glyphCacheBytes = kDefaultGlyphCacheBytes);
    ~SoftwareRenderBackend() override;
    SoftwareRenderBackend(const SoftwareRenderBackend&) = delete;
    SoftwareRenderBackend& operator=(const SoftwareRenderBackend&) = delete;
    SoftwareRenderBackend(SoftwareRenderBackend&&) = delete;
    SoftwareRenderBackend& operator=(SoftwareRenderBackend&&) = delete;

    [[nodiscard]] Expected<render::RenderTargetId>
    createTarget(const render::RenderTargetDesc& desc) override;
    [[nodiscard]] Expected<void> destroyTarget(render::RenderTargetId id) override;
    [[nodiscard]] Expected<void> resizeTarget(render::RenderTargetId id,
                                              const render::RenderTargetDesc& desc) override;
    [[nodiscard]] Expected<void> submit(render::RenderTargetId id,
                                        const render::DrawList& frame) override;
    [[nodiscard]] Expected<void> present(render::RenderTargetId id) override;
    /// The front buffer, or a region of it; ready at once (SPEC-0025 rule 5).
    [[nodiscard]] tasks::AsyncResult<render::CapturedFrame>
    capture(render::RenderTargetId id, std::optional<Rect> region) override;

    /// Surfaces are images in memory: the application fills one with writeSurface().
    [[nodiscard]] Expected<render::SurfaceId> createSurface(render::SurfaceSize size) override;
    [[nodiscard]] Expected<void> resizeSurface(render::SurfaceId id,
                                               render::SurfaceSize size) override;
    [[nodiscard]] Expected<void> destroySurface(render::SurfaceId id) override;
    /// Replaces surface `id`'s pixels with `image` (straight-alpha sRGB, row 0 on top). Fails with
    /// NotFound for an unknown id and InvalidArgument if `image` is not the surface's size.
    [[nodiscard]] Expected<void> writeSurface(render::SurfaceId id,
                                              const render::Image& image) override;

    /// The image the last submit() rendered. NotFound for an unknown or destroyed id.
    [[nodiscard]] Expected<render::Image> backBuffer(render::RenderTargetId id) const;
    /// The image the last present() showed (transparent before any present). NotFound as above.
    [[nodiscard]] Expected<render::Image> frontBuffer(render::RenderTargetId id) const;

private:
    struct Target {
        render::RenderTargetDesc desc;
        render::Image back;
        render::Image front;
    };

    const render::FontRasterizer* m_glyphs = nullptr; ///< Borrowed; null: no text (rule 8).
    std::unique_ptr<detail::GlyphCache> m_glyphCache; ///< Null when m_glyphs is.
    std::map<std::uint64_t, Target> m_targets;
    std::uint64_t m_nextId = 1; ///< Ids start at 1 and are never reused.
    std::map<std::uint64_t, render::Image> m_surfaces;
    std::uint64_t m_nextSurface = 1; ///< As m_nextId, for surfaces.
};

} // namespace coil::render_software
