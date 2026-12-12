#include "shape_batch.hpp"

#include "glyph_atlas.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/text.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace coil::render_opengl::detail {

namespace {

using render::CornerRadii;

PixelBox intersect(PixelBox a, PixelBox b) {
    return PixelBox{.x0 = std::max(a.x0, b.x0),
                    .y0 = std::max(a.y0, b.y0),
                    .x1 = std::min(a.x1, b.x1),
                    .y1 = std::min(a.y1, b.y1)};
}

/// The rect in pixel space; empty if any component is not finite.
PixelBox toPixels(Rect rect, float scale) {
    const PixelBox box{.x0 = rect.origin.x * scale,
                       .y0 = rect.origin.y * scale,
                       .x1 = (rect.origin.x + rect.size.width) * scale,
                       .y1 = (rect.origin.y + rect.size.height) * scale};
    if (!std::isfinite(box.x0) || !std::isfinite(box.y0) || !std::isfinite(box.x1) ||
        !std::isfinite(box.y1)) {
        return PixelBox{};
    }
    return box;
}

/// The box grown by one pixel on each side, for distance-based coverage ramps.
PixelBox grown(PixelBox box) {
    return PixelBox{
        .x0 = box.x0 - 1.0F, .y0 = box.y0 - 1.0F, .x1 = box.x1 + 1.0F, .y1 = box.y1 + 1.0F};
}

std::array<float, 4> toArray(PixelBox box) {
    return {box.x0, box.y0, box.x1, box.y1};
}

/// Radii in pixels; NaN and negative radii become 0, as render_software treats them.
std::array<float, 4> toPixelRadii(CornerRadii radii, float scale) {
    const auto clean = [scale](float radius) {
        const float scaled = radius * scale;
        return std::isnan(scaled) ? 0.0F : std::max(0.0F, scaled);
    };
    return {clean(radii.topLeft), clean(radii.topRight), clean(radii.bottomRight),
            clean(radii.bottomLeft)};
}

float clampComponent(float value) {
    return std::isnan(value) ? 0.0F : std::clamp(value, 0.0F, 1.0F);
}

/// Premultiplied colour of a solid paint; nullopt for gradients (they draw nothing yet).
std::optional<std::array<float, 4>> premultiplied(const render::Paint& paint) {
    const auto* color = std::get_if<render::Color>(&paint);
    if (color == nullptr) {
        return std::nullopt;
    }
    const float alpha = clampComponent(color->a);
    return std::array<float, 4>{clampComponent(color->r) * alpha, clampComponent(color->g) * alpha,
                                clampComponent(color->b) * alpha, alpha};
}

class Builder {
public:
    Builder(float scale, std::uint32_t width, std::uint32_t height, GlyphSource glyphs,
            const SurfaceTextures& surfaces)
        : m_scale{scale}
        , m_glyphs{glyphs}
        , m_surfaces{&surfaces}
        , m_target{.x0 = 0.0F,
                   .y0 = 0.0F,
                   .x1 = static_cast<float>(width),
                   .y1 = static_cast<float>(height)}
        , m_clips{m_target} {}

    void add(const render::DrawCommand& command) {
        std::visit([this](const auto& value) { addCommand(value); }, command);
    }

    [[nodiscard]] std::vector<ShapeInstance> take() { return std::move(m_instances); }

    /// Whether building must stop: an error, or a full atlas.
    [[nodiscard]] bool stopped() const noexcept { return m_error.has_value() || m_atlasFull; }

    [[nodiscard]] const std::optional<Error>& error() const noexcept { return m_error; }

    [[nodiscard]] bool atlasFull() const noexcept { return m_atlasFull; }

private:
    void addCommand(const render::FillRect& command) {
        const PixelBox box = toPixels(command.rect, m_scale);
        ShapeInstance shape;
        shape.box = toArray(box);
        shape.params = {static_cast<float>(ShapeKind::Rect), 0.0F, 0.0F, 0.0F};
        push(command.paint, box, box, shape);
    }

    void addCommand(const render::FillRoundedRect& command) {
        const PixelBox box = toPixels(command.rect, m_scale);
        ShapeInstance shape;
        shape.box = toArray(box);
        shape.radii = toPixelRadii(command.radii, m_scale);
        shape.params = {static_cast<float>(ShapeKind::RoundedRect), 0.0F, 0.0F, 0.0F};
        push(command.paint, box, grown(box), shape);
    }

    void addCommand(const render::StrokeBorder& command) {
        const PixelBox outer = toPixels(command.rect, m_scale);
        const float width = command.width * m_scale;
        const PixelBox inner{.x0 = outer.x0 + width,
                             .y0 = outer.y0 + width,
                             .x1 = outer.x1 - width,
                             .y1 = outer.y1 - width};
        ShapeInstance shape;
        shape.box = toArray(outer);
        shape.radii = toPixelRadii(command.radii, m_scale);
        if (!inner.isEmpty()) {
            shape.inner = toArray(inner);
            for (std::size_t corner = 0; corner < shape.radii.size(); ++corner) {
                shape.innerRadii.at(corner) = std::max(0.0F, shape.radii.at(corner) - width);
            }
        }
        shape.params = {static_cast<float>(ShapeKind::Border), 0.0F, 0.0F, 0.0F};
        push(command.paint, outer, grown(outer), shape);
    }

    void addCommand(const render::PushClip& command) {
        m_clips.push_back(intersect(m_clips.back(), toPixels(command.rect, m_scale)));
    }

    void addCommand(const render::PopClip& /*command*/) {
        if (m_clips.size() > 1) {
            m_clips.pop_back();
        }
    }

    void addCommand(const render::DrawGlyphRun& command) {
        if (command.run.glyphs.empty()) {
            return;
        }
        if (m_glyphs.rasterizer == nullptr || m_glyphs.atlas == nullptr) {
            m_error = Error{ErrorCode::Unavailable, "no FontRasterizer for glyph runs"};
            return;
        }
        const std::optional<std::array<float, 4>> color = premultiplied(command.color);
        const float pixelSize = command.run.size * m_scale;
        for (const render::ShapedGlyph& glyph : command.run.glyphs) {
            Expected<std::optional<PlacedGlyph>> placed = m_glyphs.atlas->place(
                *m_glyphs.rasterizer, command.run.font, glyph.glyph, pixelSize);
            if (!placed) {
                m_error = placed.error();
                return;
            }
            if (!placed->has_value()) {
                m_atlasFull = true;
                return;
            }
            const PlacedGlyph& bitmap = **placed;
            if (bitmap.width == 0 || bitmap.height == 0) {
                continue;
            }
            const auto penX =
                static_cast<float>(std::lround((command.origin.x + glyph.position.x) * m_scale));
            const auto penY =
                static_cast<float>(std::lround((command.origin.y + glyph.position.y) * m_scale));
            const float left = penX + static_cast<float>(bitmap.left);
            const float top = penY - static_cast<float>(bitmap.top);
            const PixelBox box{.x0 = left,
                               .y0 = top,
                               .x1 = left + static_cast<float>(bitmap.width),
                               .y1 = top + static_cast<float>(bitmap.height)};
            ShapeInstance shape;
            shape.box = toArray(box);
            shape.inner = {static_cast<float>(bitmap.atlasX), static_cast<float>(bitmap.atlasY),
                           0.0F, 0.0F};
            shape.params = {static_cast<float>(ShapeKind::Glyph), 0.0F, 0.0F, 0.0F};
            pushColored(color, box, box, shape);
        }
    }

    void addCommand(const render::DrawSurface& command) {
        const auto found = m_surfaces->find(command.surface.value);
        if (found == m_surfaces->end()) {
            m_error = Error{ErrorCode::NotFound, "unknown surface"};
            return;
        }
        const SurfaceTexture& surface = found->second;
        if (surface.size.isEmpty()) {
            return;
        }
        const PixelBox box = toPixels(command.rect, m_scale);
        ShapeInstance shape;
        shape.box = toArray(box);
        shape.inner = {0.0F, 0.0F, static_cast<float>(surface.size.width),
                       static_cast<float>(surface.size.height)};
        shape.params = {static_cast<float>(ShapeKind::Surface), static_cast<float>(surface.texture),
                        0.0F, 0.0F};
        pushColored(std::array<float, 4>{1.0F, 1.0F, 1.0F, 1.0F}, box, box, shape);
    }

    /// Adds `shape` over the whole pixels of `bounds` inside the clip, unless nothing is drawn.
    void push(const render::Paint& paint, PixelBox box, PixelBox bounds, ShapeInstance shape) {
        pushColored(premultiplied(paint), box, bounds, shape);
    }

    void pushColored(const std::optional<std::array<float, 4>>& color, PixelBox box,
                     PixelBox bounds, ShapeInstance shape) {
        const PixelBox clip = m_clips.back();
        const PixelBox area = intersect(intersect(bounds, clip), m_target);
        if (!color || box.isEmpty() || area.isEmpty()) {
            return;
        }
        const PixelBox quad{.x0 = std::floor(area.x0),
                            .y0 = std::floor(area.y0),
                            .x1 = std::ceil(area.x1),
                            .y1 = std::ceil(area.y1)};
        shape.quad = toArray(quad);
        shape.color = *color;
        shape.clip = toArray(clip);
        m_instances.push_back(shape);
    }

    float m_scale;
    GlyphSource m_glyphs;
    const SurfaceTextures* m_surfaces;
    std::optional<Error> m_error;
    bool m_atlasFull = false;
    PixelBox m_target;
    std::vector<PixelBox> m_clips; ///< The first entry is the whole target.
    std::vector<ShapeInstance> m_instances;
};

} // namespace

Expected<std::optional<std::vector<ShapeInstance>>>
buildShapes(const render::DrawList& frame, float scale, std::uint32_t width, std::uint32_t height,
            GlyphSource glyphs, const SurfaceTextures& surfaces) {
    Builder builder{scale, width, height, glyphs, surfaces};
    for (const render::DrawCommand& command : frame.commands()) {
        builder.add(command);
        if (builder.stopped()) {
            break;
        }
    }
    if (builder.error()) {
        return std::unexpected{*builder.error()};
    }
    if (builder.atlasFull()) {
        return std::optional<std::vector<ShapeInstance>>{};
    }
    return builder.take();
}

} // namespace coil::render_opengl::detail
