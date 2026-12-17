#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/tessellate.hpp>
#include <coil/render/text.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace coil::render {

namespace {

/// Finite, with a positive width and height (rule 4).
bool isDrawable(Rect rect) {
    return std::isfinite(rect.origin.x) && std::isfinite(rect.origin.y) &&
           std::isfinite(rect.size.width) && std::isfinite(rect.size.height) &&
           rect.size.width > 0.0F && rect.size.height > 0.0F;
}

/// Half the rect's smaller side: the largest radius or border width that fits.
float halfSmallerSide(Rect rect) {
    return std::min(rect.size.width, rect.size.height) / 2.0F;
}

/// NaN or negative -> 0; then at most `limit` (rule 5).
float normalizeRadius(float radius, float limit) {
    if (std::isnan(radius) || radius < 0.0F) {
        return 0.0F;
    }
    return std::min(radius, limit);
}

CornerRadii normalize(CornerRadii radii, Rect rect) {
    const float limit = halfSmallerSide(rect);
    return CornerRadii{.topLeft = normalizeRadius(radii.topLeft, limit),
                       .topRight = normalizeRadius(radii.topRight, limit),
                       .bottomRight = normalizeRadius(radii.bottomRight, limit),
                       .bottomLeft = normalizeRadius(radii.bottomLeft, limit)};
}

bool isFinite(Point point) {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

/// Triangles to draw, every index in range and every value finite (rule 8).
bool isDrawable(const Mesh& mesh) {
    const auto count = mesh.vertices.size();
    return !mesh.indices.empty() && mesh.indices.size() % 3 == 0 && std::isfinite(mesh.halfWidth) &&
           mesh.halfWidth >= 0.0F &&
           std::ranges::all_of(mesh.indices,
                               [count](std::uint32_t index) { return index < count; }) &&
           std::ranges::all_of(mesh.vertices, [](const MeshVertex& vertex) {
               return isFinite(vertex.position) && isFinite(vertex.coreOffset) &&
                      isFinite(vertex.fringeOffset) && std::isfinite(vertex.coverage);
           });
}

} // namespace

Painter::~Painter() {
    while (!m_faded.empty()) {
        popOpacity();
    }
    for (; m_clipDepth > 0; --m_clipDepth) {
        m_target->append(PopClip{});
    }
}

void Painter::fillRect(Rect rect, const Paint& paint) {
    if (isDrawable(rect)) {
        m_target->append(FillRect{.rect = rect, .paint = paint});
    }
}

void Painter::fillRoundedRect(Rect rect, CornerRadii radii, const Paint& paint) {
    if (isDrawable(rect)) {
        m_target->append(
            FillRoundedRect{.rect = rect, .radii = normalize(radii, rect), .paint = paint});
    }
}

void Painter::strokeBorder(Rect rect, CornerRadii radii, float width, const Paint& paint) {
    if (!isDrawable(rect) || !std::isfinite(width) || width <= 0.0F) {
        return;
    }
    m_target->append(StrokeBorder{.rect = rect,
                                  .radii = normalize(radii, rect),
                                  .width = std::min(width, halfSmallerSide(rect)),
                                  .paint = paint});
}

void Painter::pushClip(Rect rect) {
    const Rect clip = isDrawable(rect) ? rect : Rect{.origin = rect.origin, .size = {}};
    m_target->append(PushClip{.rect = clip});
    ++m_clipDepth;
}

void Painter::popClip() {
    if (m_clipDepth == 0) {
        return;
    }
    m_target->append(PopClip{});
    --m_clipDepth;
}

void Painter::pushOpacity(float opacity) {
    m_faded.push_back({.first = m_target->commands().size(),
                       .opacity = std::isnan(opacity) ? 0.0F : std::clamp(opacity, 0.0F, 1.0F)});
}

void Painter::popOpacity() {
    if (m_faded.empty()) {
        return;
    }
    const Faded faded = m_faded.back();
    m_faded.pop_back();
    if (faded.opacity < 1.0F) {
        m_target->fade(faded.first, faded.opacity);
    }
}

void Painter::drawShadow(Rect box, CornerRadii radii, const Shadow& shadow) {
    const Rect rect{
        .origin = {.x = box.origin.x + shadow.offset.x, .y = box.origin.y + shadow.offset.y},
        .size = box.size};
    if (isDrawable(rect) && shadow.color.a > 0.0F) {
        m_target->append(FillRoundedRect{
            .rect = rect,
            .radii = normalize(radii, rect),
            .paint = shadow.color,
            .softness = std::isfinite(shadow.softness) ? std::max(shadow.softness, 0.0F) : 0.0F});
    }
}

void Painter::drawGlyphRun(Point origin, const ShapedRun& run, Color color) {
    const bool validSize = std::isfinite(run.size) && run.size > 0.0F;
    if (run.glyphs.empty() || !validSize || !std::isfinite(origin.x) || !std::isfinite(origin.y)) {
        return;
    }
    m_target->append(DrawGlyphRun{.origin = origin, .run = run, .color = color});
}

void Painter::drawSurface(Rect rect, SurfaceId surface, const SurfaceView& view) {
    const std::array values{view.part.origin.x,    view.part.origin.y, view.part.size.width,
                            view.part.size.height, view.tint.r,        view.tint.g,
                            view.tint.b,           view.tint.a};
    if (!isDrawable(rect) ||
        !std::ranges::all_of(values, [](float value) { return std::isfinite(value); })) {
        return;
    }
    m_target->append(DrawSurface{.rect = rect, .surface = surface, .view = view});
}

void Painter::drawNineSlice(Rect rect, SurfaceId surface, SurfaceSize size, Insets borders,
                            float borderScale, const SurfaceView& view) {
    const auto width = static_cast<float>(size.width);
    const auto height = static_cast<float>(size.height);
    // Less than 1 where the borders would meet inside the rectangle.
    const float across = (borders.left + borders.right) * borderScale;
    const float down = (borders.top + borders.bottom) * borderScale;
    const float fit = std::min({1.0F, across > 0.0F ? rect.size.width / across : 1.0F,
                                down > 0.0F ? rect.size.height / down : 1.0F}) *
                      borderScale;
    const std::array fromX{0.0F, borders.left, width - borders.right, width};
    const std::array fromY{0.0F, borders.top, height - borders.bottom, height};
    const std::array toX{rect.left(), rect.left() + (borders.left * fit),
                         rect.right() - (borders.right * fit), rect.right()};
    const std::array toY{rect.top(), rect.top() + (borders.top * fit),
                         rect.bottom() - (borders.bottom * fit), rect.bottom()};
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t column = 0; column < 3; ++column) {
            SurfaceView slice = view;
            slice.part = Rect{.origin = {.x = fromX.at(column), .y = fromY.at(row)},
                              .size = {.width = fromX.at(column + 1) - fromX.at(column),
                                       .height = fromY.at(row + 1) - fromY.at(row)}};
            if (slice.part.size.width <= 0.0F || slice.part.size.height <= 0.0F) {
                continue; // Nothing of the surface is there; an empty part would mean all of it.
            }
            drawSurface(Rect{.origin = {.x = toX.at(column), .y = toY.at(row)},
                             .size = {.width = toX.at(column + 1) - toX.at(column),
                                      .height = toY.at(row + 1) - toY.at(row)}},
                        surface, slice);
        }
    }
}

void Painter::fillPath(const Path& path, const Paint& paint, FillRule rule) {
    if (!path.empty() && path.isFinite()) {
        fillMesh(tessellateFill(path, rule), paint);
    }
}

void Painter::strokePath(const Path& path, const StrokeStyle& style, const Paint& paint) {
    if (!path.empty() && path.isFinite() && std::isfinite(style.width) && style.width > 0.0F) {
        fillMesh(tessellateStroke(path, style), paint);
    }
}

void Painter::fillMesh(Mesh mesh, const Paint& paint) {
    if (isDrawable(mesh)) {
        m_target->append(FillMesh{.mesh = std::move(mesh), .paint = paint});
    }
}

} // namespace coil::render
