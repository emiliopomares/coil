#pragma once

#include "content_model.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>

#include <cstdint>
#include <optional>

namespace viewport_demo {

/// `source` scaled to width x height by area averaging (each output pixel is the mean of the source
/// area it covers, weighted by alpha so transparent pixels add no colour). Empty if either size or
/// the source is empty.
[[nodiscard]] coil::Image resampled(const coil::Image& source, std::uint32_t width,
                                    std::uint32_t height);

/// The card icons, as surfaces of the window's renderer drawn 1:1: kept at `side` DIPs times the
/// display scale in pixels, made again from the source images whenever that changes.
class ContentIcons {
public:
    /// Borrows `renderer`, which must outlive the icons. Makes no surface yet.
    ContentIcons(coil::render::RenderBackend& renderer, coil::Image texture, coil::Image fbx,
                 float side);

    ContentIcons(const ContentIcons&) = delete;
    ContentIcons& operator=(const ContentIcons&) = delete;
    ContentIcons(ContentIcons&&) = delete;
    ContentIcons& operator=(ContentIcons&&) = delete;
    ~ContentIcons() = default;

    /// Makes or remakes the surfaces for display `scale`. Nothing to do if the pixel size is the
    /// same as last time.
    [[nodiscard]] coil::foundation::Expected<void> update(float scale);

    /// The surface showing `kind`'s icon, or nullopt before update() made one.
    [[nodiscard]] std::optional<coil::render::SurfaceId> surface(ContentKind kind) const noexcept;

    /// The icons' side in DIPs.
    [[nodiscard]] float side() const noexcept { return m_side; }

    /// Destroys the surfaces; call once frames have stopped.
    [[nodiscard]] coil::foundation::Expected<void> release();

private:
    struct Icon {
        coil::Image source;
        std::optional<coil::render::SurfaceId> surface;
    };

    [[nodiscard]] coil::foundation::Expected<void> remake(Icon& icon,
                                                          coil::render::SurfaceSize size);

    coil::render::RenderBackend* m_renderer;
    Icon m_texture;
    Icon m_fbx;
    float m_side;
    coil::render::SurfaceSize m_size{};
};

} // namespace viewport_demo
