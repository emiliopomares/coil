#include "shape_batch.hpp"

#include "glyph_atlas.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <type_traits>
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

/// The box grown by `by` pixels on each side, for distance-based coverage ramps.
PixelBox grown(PixelBox box, float by = 1.0F) {
    return PixelBox{.x0 = box.x0 - by, .y0 = box.y0 - by, .x1 = box.x1 + by, .y1 = box.y1 + by};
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

/// Premultiplied colour of a solid paint; nullopt for gradients.
std::optional<std::array<float, 4>> premultiplied(const render::Paint& paint) {
    const auto* color = std::get_if<render::Color>(&paint);
    if (color == nullptr) {
        return std::nullopt;
    }
    const float alpha = clampComponent(color->a);
    return std::array<float, 4>{clampComponent(color->r) * alpha, clampComponent(color->g) * alpha,
                                clampComponent(color->b) * alpha, alpha};
}

/// The part of a surface of `size` that `view` shows, in its pixels (SurfaceView::part).
PixelBox surfacePart(const render::SurfaceView& view, render::SurfaceSize size) {
    const PixelBox whole{.x0 = 0.0F,
                         .y0 = 0.0F,
                         .x1 = static_cast<float>(size.width),
                         .y1 = static_cast<float>(size.height)};
    if (view.part.size.width <= 0.0F || view.part.size.height <= 0.0F) {
        return whole;
    }
    return intersect(whole, toPixels(view.part, 1.0F));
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

    [[nodiscard]] ShapeFrame take() {
        ShapeFrame frame{.instances = std::move(m_instances),
                         .corners = std::move(m_corners),
                         .paints = {},
                         .paintWidth = 0,
                         .paintRows = static_cast<std::uint32_t>(m_paintRows.size())};
        for (const std::vector<std::array<float, 4>>& row : m_paintRows) {
            frame.paintWidth = std::max(frame.paintWidth, static_cast<std::uint32_t>(row.size()));
        }
        for (std::vector<std::array<float, 4>>& row : m_paintRows) {
            row.resize(frame.paintWidth);
            frame.paints.insert(frame.paints.end(), row.begin(), row.end());
        }
        return frame;
    }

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
        const float softness = std::max(command.softness * m_scale, 0.0F);
        shape.inner.at(0) = softness;
        push(command.paint, box, grown(box, 1.0F + (softness / 2.0F)), shape);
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
                *m_glyphs.rasterizer, render::fontOf(command.run, glyph), glyph.glyph, pixelSize);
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
                           bitmap.colored ? 1.0F : 0.0F, 0.0F};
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
        const PixelBox part = surfacePart(command.view, surface.size);
        if (surface.size.isEmpty() || part.isEmpty()) {
            return;
        }
        const PixelBox box = toPixels(command.rect, m_scale);
        ShapeInstance shape;
        shape.box = toArray(box);
        shape.inner = toArray(part);
        shape.innerRadii = {static_cast<float>(surface.size.height),
                            command.view.smooth ? 1.0F : 0.0F, 0.0F, 0.0F};
        shape.params = {static_cast<float>(ShapeKind::Surface), static_cast<float>(surface.texture),
                        0.0F, 0.0F};
        const render::Color tint = command.view.tint;
        pushColored(std::array<float, 4>{tint.r * tint.a, tint.g * tint.a, tint.b * tint.a, tint.a},
                    box, box, shape);
    }

    /// Adds `shape` over the whole pixels of `bounds` inside the clip, unless nothing is drawn.
    void push(const render::Paint& paint, PixelBox box, PixelBox bounds, ShapeInstance shape) {
        if (const std::optional<std::array<float, 4>> color = premultiplied(paint)) {
            pushColored(color, box, bounds, shape);
            return;
        }
        if (!drawsAnything(paint)) {
            return;
        }
        const PixelBox area = intersect(intersect(bounds, m_clips.back()), m_target);
        if (box.isEmpty() || area.isEmpty()) {
            return;
        }
        shape.params.at(2) = paintRow(paint);
        pushColored(std::array<float, 4>{}, box, bounds, shape);
    }

    void addCommand(const render::FillMesh& command) {
        const render::Mesh& mesh = command.mesh;
        if (mesh.indices.empty() || !drawsAnything(command.paint)) {
            return;
        }
        PixelBox bounds{.x0 = std::numeric_limits<float>::max(),
                        .y0 = std::numeric_limits<float>::max(),
                        .x1 = std::numeric_limits<float>::lowest(),
                        .y1 = std::numeric_limits<float>::lowest()};
        m_points.clear();
        for (const render::MeshVertex& vertex : mesh.vertices) {
            const Point pixel = render::vertexPixel(mesh, vertex, m_scale);
            const std::array<float, 3> point{snap(pixel.x), snap(pixel.y),
                                             render::vertexCoverage(mesh, vertex, m_scale)};
            bounds = PixelBox{.x0 = std::min(bounds.x0, point.at(0)),
                              .y0 = std::min(bounds.y0, point.at(1)),
                              .x1 = std::max(bounds.x1, point.at(0) + 1.0F),
                              .y1 = std::max(bounds.y1, point.at(1) + 1.0F)};
            m_points.push_back(point);
        }
        const PixelBox clip = m_clips.back();
        if (intersect(intersect(bounds, clip), m_target).isEmpty()) {
            return;
        }
        const std::optional<std::array<float, 4>> solid = premultiplied(command.paint);
        const float row = solid ? 0.0F : paintRow(command.paint);
        const std::array<float, 4> color = solid.value_or(std::array<float, 4>{});
        const auto first = static_cast<float>(m_corners.size());
        for (const std::uint32_t index : mesh.indices) {
            const std::array<float, 3>& point = m_points.at(index);
            m_corners.push_back(MeshCorner{.point = {point.at(0), point.at(1), point.at(2), row},
                                           .color = color,
                                           .clip = toArray(clip)});
        }
        ShapeInstance shape;
        shape.params = {static_cast<float>(ShapeKind::Mesh), first,
                        static_cast<float>(mesh.indices.size()), 0.0F};
        m_instances.push_back(shape);
    }

    /// `pixels` snapped to 1/256 pixel, as render_software snaps (SPEC-0054 rule 5).
    static float snap(float pixels) {
        constexpr float kSubpixels = 256.0F;
        constexpr auto kFarthest = static_cast<float>(1U << 20U);
        return std::round(std::clamp(pixels, -kFarthest, kFarthest) * kSubpixels) / kSubpixels;
    }

    /// A solid colour, or a gradient with at least one stop.
    static bool drawsAnything(const render::Paint& paint) {
        return std::visit(
            [](const auto& value) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, render::Color>) {
                    return true;
                } else {
                    return !value.stops.empty();
                }
            },
            paint);
    }

    /// The gradient's row in the paint table, plus 1, added on first use in this frame.
    float paintRow(const render::Paint& paint) {
        struct Header {
            float kind;
            std::array<float, 4> geometry;
        };

        const Header header = std::visit(
            [](const auto& value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, render::LinearGradient>) {
                    return Header{
                        .kind = 0.0F,
                        .geometry = {value.start.x, value.start.y, value.end.x, value.end.y}};
                } else if constexpr (std::is_same_v<T, render::RadialGradient>) {
                    return Header{.kind = 1.0F,
                                  .geometry = {value.center.x, value.center.y, value.radius, 0.0F}};
                } else if constexpr (std::is_same_v<T, render::SweepGradient>) {
                    return Header{
                        .kind = 2.0F,
                        .geometry = {value.center.x, value.center.y, value.startAngle, 0.0F}};
                } else {
                    return Header{.kind = 0.0F, .geometry = {}};
                }
            },
            paint);
        const std::vector<render::GradientStop>& stops = std::visit(
            [this](const auto& value) -> const std::vector<render::GradientStop>& {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, render::Color>) {
                    return m_noStops;
                } else {
                    return value.stops;
                }
            },
            paint);
        std::vector<std::array<float, 4>> row;
        row.reserve(paintTexels(stops.size()));
        row.push_back(
            {header.kind, header.geometry.at(0), header.geometry.at(1), header.geometry.at(2)});
        row.push_back({header.geometry.at(3), static_cast<float>(stops.size()), 0.0F, 0.0F});
        for (const render::GradientStop& stop : stops) {
            row.push_back({stop.offset, 0.0F, 0.0F, 0.0F});
            row.push_back({stop.color.r, stop.color.g, stop.color.b, stop.color.a});
        }
        m_paintRows.push_back(std::move(row));
        return static_cast<float>(m_paintRows.size());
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
    std::vector<MeshCorner> m_corners;
    std::vector<std::vector<std::array<float, 4>>> m_paintRows;
    std::vector<std::array<float, 3>> m_points; ///< The current mesh's vertices, in pixels.
    std::vector<render::GradientStop> m_noStops;
};

} // namespace

Expected<std::optional<ShapeFrame>> buildFrame(const render::DrawList& frame, float scale,
                                               std::uint32_t width, std::uint32_t height,
                                               GlyphSource glyphs,
                                               const SurfaceTextures& surfaces) {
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
        return std::optional<ShapeFrame>{};
    }
    return builder.take();
}

Expected<std::optional<std::vector<ShapeInstance>>>
buildShapes(const render::DrawList& frame, float scale, std::uint32_t width, std::uint32_t height,
            GlyphSource glyphs, const SurfaceTextures& surfaces) {
    Expected<std::optional<ShapeFrame>> built =
        buildFrame(frame, scale, width, height, glyphs, surfaces);
    if (!built) {
        return std::unexpected{built.error()};
    }
    if (!built->has_value()) {
        return std::optional<std::vector<ShapeInstance>>{};
    }
    return std::move((*built)->instances);
}

} // namespace coil::render_opengl::detail
