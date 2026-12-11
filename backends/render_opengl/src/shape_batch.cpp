#include "shape_batch.hpp"

#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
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
    Builder(float scale, std::uint32_t width, std::uint32_t height)
        : m_scale{scale}
        , m_target{.x0 = 0.0F,
                   .y0 = 0.0F,
                   .x1 = static_cast<float>(width),
                   .y1 = static_cast<float>(height)}
        , m_clips{m_target} {}

    void add(const render::DrawCommand& command) {
        std::visit([this](const auto& value) { addCommand(value); }, command);
    }

    [[nodiscard]] std::vector<ShapeInstance> take() { return std::move(m_instances); }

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

    void addCommand(const render::DrawGlyphRun& /*command*/) {}

    /// Adds `shape` over the whole pixels of `bounds` inside the clip, unless nothing is drawn.
    void push(const render::Paint& paint, PixelBox box, PixelBox bounds, ShapeInstance shape) {
        const std::optional<std::array<float, 4>> color = premultiplied(paint);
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
    PixelBox m_target;
    std::vector<PixelBox> m_clips; ///< The first entry is the whole target.
    std::vector<ShapeInstance> m_instances;
};

} // namespace

std::vector<ShapeInstance> buildShapes(const render::DrawList& frame, float scale,
                                       std::uint32_t width, std::uint32_t height) {
    Builder builder{scale, width, height};
    for (const render::DrawCommand& command : frame.commands()) {
        builder.add(command);
    }
    return builder.take();
}

} // namespace coil::render_opengl::detail
