#pragma once

#include "content_model.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>

#include <cstdint>
#include <optional>
#include <vector>

namespace viewport_demo {

/// `source` scaled to width x height by area averaging (each output pixel is the mean of the source
/// area it covers, weighted by alpha so transparent pixels add no colour). Empty if either size or
/// the source is empty.
[[nodiscard]] coil::Image resampled(const coil::Image& source, std::uint32_t width,
                                    std::uint32_t height);

/// The card icons, as surfaces drawn 1:1, kept at `side` DIPs times the display scale in pixels.
/// Each window has its own renderer, and a surface belongs to one renderer, so every renderer gets
/// its own surfaces: use() picks the renderer whose surfaces surface() returns, before that
/// window paints.
class ContentIcons {
public:
    /// Makes no surface yet.
    ContentIcons(coil::Image texture, coil::Image fbx, float side);

    ContentIcons(const ContentIcons&) = delete;
    ContentIcons& operator=(const ContentIcons&) = delete;
    ContentIcons(ContentIcons&&) = delete;
    ContentIcons& operator=(ContentIcons&&) = delete;
    ~ContentIcons() = default;

    /// Makes `renderer`'s surfaces for display `scale` (or remakes them if the pixel size changed)
    /// and has surface() return them from now on. Borrows `renderer` until release(renderer).
    [[nodiscard]] coil::foundation::Expected<void> use(coil::render::RenderBackend& renderer,
                                                       float scale);

    /// The surface showing `kind`'s icon in the renderer last given to use(), or nullopt before
    /// that (or after that renderer was released).
    [[nodiscard]] std::optional<coil::render::SurfaceId> surface(ContentKind kind) const noexcept;

    /// The icons' side in DIPs.
    [[nodiscard]] float side() const noexcept { return m_side; }

    /// Destroys `renderer`'s surfaces and forgets it; call with its context current, before it
    /// goes. Nothing to do for a renderer never used.
    [[nodiscard]] coil::foundation::Expected<void> release(coil::render::RenderBackend& renderer);

    /// Destroys every renderer's surfaces; call once frames have stopped.
    [[nodiscard]] coil::foundation::Expected<void> release();

private:
    /// One renderer's surfaces.
    struct Surfaces {
        coil::render::RenderBackend* renderer;
        std::optional<coil::render::SurfaceId> texture;
        std::optional<coil::render::SurfaceId> fbx;
        coil::render::SurfaceSize size{};
    };

    /// Makes or resizes `surface` in `renderer` at `size` and writes `source` into it.
    [[nodiscard]] static coil::foundation::Expected<void>
    remake(coil::render::RenderBackend& renderer, std::optional<coil::render::SurfaceId>& surface,
           const coil::Image& source, coil::render::SurfaceSize size);
    [[nodiscard]] static coil::foundation::Expected<void> destroy(Surfaces& surfaces);

    coil::Image m_texture;
    coil::Image m_fbx;
    float m_side;
    std::vector<Surfaces> m_surfaces;
    /// The renderer use() picked last, if not released since.
    coil::render::RenderBackend* m_active = nullptr;
};

} // namespace viewport_demo
