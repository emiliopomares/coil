#include "rasterizer.hpp"

#include "glyph_cache.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/image.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/text.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace coil::render_software::detail {

namespace {

using render::Color;
using render::CornerRadii;
using render::DrawCommand;
using render::Image;
using render::Paint;
using render::Pixel;

/// An axis-aligned box in pixel space, [x0, x1) x [y0, y1).
struct Box {
    float x0 = 0.0F;
    float y0 = 0.0F;
    float x1 = 0.0F;
    float y1 = 0.0F;

    /// Also true when a coordinate is NaN.
    [[nodiscard]] bool isEmpty() const noexcept { return !(x1 > x0) || !(y1 > y0); }
};

Box intersect(Box a, Box b) {
    return Box{.x0 = std::max(a.x0, b.x0),
               .y0 = std::max(a.y0, b.y0),
               .x1 = std::min(a.x1, b.x1),
               .y1 = std::min(a.y1, b.y1)};
}

/// The rect in pixel space; empty if any component is not finite.
Box toPixels(Rect rect, float scale) {
    const Box box{.x0 = rect.origin.x * scale,
                  .y0 = rect.origin.y * scale,
                  .x1 = (rect.origin.x + rect.size.width) * scale,
                  .y1 = (rect.origin.y + rect.size.height) * scale};
    if (!std::isfinite(box.x0) || !std::isfinite(box.y0) || !std::isfinite(box.x1) ||
        !std::isfinite(box.y1)) {
        return Box{};
    }
    return box;
}

CornerRadii scaled(CornerRadii radii, float scale) {
    return CornerRadii{.topLeft = radii.topLeft * scale,
                       .topRight = radii.topRight * scale,
                       .bottomRight = radii.bottomRight * scale,
                       .bottomLeft = radii.bottomLeft * scale};
}

/// Area of pixel (x, y)'s unit square inside `box` (rule 4, rects and clips).
float areaCoverage(Box box, float x, float y) {
    const float width = std::max(0.0F, std::min(x + 1.0F, box.x1) - std::max(x, box.x0));
    const float height = std::max(0.0F, std::min(y + 1.0F, box.y1) - std::max(y, box.y0));
    return width * height;
}

/// The radius of the corner on the given side (y grows downwards).
float cornerRadius(CornerRadii radii, bool right, bool bottom) {
    if (bottom) {
        return right ? radii.bottomRight : radii.bottomLeft;
    }
    return right ? radii.topRight : radii.topLeft;
}

/// Signed distance from (px, py) to the outline of `box` with rounded corners (negative inside).
float roundedBoxDistance(Box box, CornerRadii radii, float px, float py) {
    const float halfWidth = (box.x1 - box.x0) / 2.0F;
    const float halfHeight = (box.y1 - box.y0) / 2.0F;
    const float x = px - (box.x0 + halfWidth);
    const float y = py - (box.y0 + halfHeight);
    const float rawRadius = cornerRadius(radii, x > 0.0F, y > 0.0F);
    const float radius =
        std::clamp(std::isnan(rawRadius) ? 0.0F : rawRadius, 0.0F, std::min(halfWidth, halfHeight));
    const float qx = std::abs(x) - halfWidth + radius;
    const float qy = std::abs(y) - halfHeight + radius;
    const float outside = std::hypot(std::max(qx, 0.0F), std::max(qy, 0.0F));
    const float inside = std::min(std::max(qx, qy), 0.0F);
    return outside + inside - radius;
}

/// A box inside which every pixel of a rounded box is fully covered: the band between the corners'
/// columns, inset half the `ramp` across the outline and half a pixel more on each side so that
/// rounding never leaves a coverage below 1.
Box solidBand(Box box, CornerRadii radii, float ramp) {
    if (box.isEmpty()) {
        return Box{};
    }
    const float limit = std::min(box.x1 - box.x0, box.y1 - box.y0) / 2.0F;
    const auto clamped = [limit](float radius) {
        return std::isnan(radius) ? 0.0F : std::clamp(radius, 0.0F, limit);
    };
    const float radius = std::max({clamped(radii.topLeft), clamped(radii.topRight),
                                   clamped(radii.bottomRight), clamped(radii.bottomLeft)});
    const float inset = (ramp + 1.0F) / 2.0F;
    return Box{.x0 = box.x0 + radius + inset,
               .y0 = box.y0 + inset,
               .x1 = box.x1 - radius - inset,
               .y1 = box.y1 - inset};
}

/// `value` as an index in [low, high]; `value` is finite.
std::uint32_t toIndex(float value, std::uint32_t low, std::uint32_t high) {
    return static_cast<std::uint32_t>(
        std::clamp(value, static_cast<float>(low), static_cast<float>(high)));
}

/// Coverage of pixel (x, y) by a rounded box: a one-pixel ramp across the outline (rule 4).
float roundedCoverage(Box box, CornerRadii radii, float x, float y) {
    if (box.isEmpty()) {
        return 0.0F;
    }
    return std::clamp(0.5F - roundedBoxDistance(box, radii, x + 0.5F, y + 0.5F), 0.0F, 1.0F);
}

/// The same with the outline blurred over `softness` pixels: a longer ramp, level at both ends.
float softCoverage(Box box, CornerRadii radii, float softness, float x, float y) {
    if (box.isEmpty()) {
        return 0.0F;
    }
    const float distance = roundedBoxDistance(box, radii, x + 0.5F, y + 0.5F);
    const float share = std::clamp(0.5F - (distance / (softness + 1.0F)), 0.0F, 1.0F);
    return share * share * (3.0F - (2.0F * share));
}

float clampComponent(float value) {
    return std::isnan(value) ? 0.0F : std::clamp(value, 0.0F, 1.0F);
}

/// Premultiplied colour, kept as floats while a frame is drawn.
struct Premultiplied {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float a = 0.0F;
};

/// A mesh corner in pixels, snapped to 1/256 pixel (SPEC-0054 rule 5), with its coverage.
struct Corner {
    std::int64_t x = 0;
    std::int64_t y = 0;
    float coverage = 0.0F;
};

/// Subpixel steps per pixel.
constexpr std::int64_t kSubpixels = 256;
/// Coordinates are kept within this many pixels of the origin, so products fit in 64 bits.
constexpr float kFarthestPixel = static_cast<float>(1U << 20U);

std::int64_t snap(float pixels) {
    return std::llround(std::clamp(pixels, -kFarthestPixel, kFarthestPixel) *
                        static_cast<float>(kSubpixels));
}

/// Twice the signed area of (a, b, p): positive when p is on the inner side of edge a -> b of a
/// triangle with positive area.
std::int64_t edgeFunction(const Corner& a, const Corner& b, std::int64_t px, std::int64_t py) {
    return ((b.x - a.x) * (py - a.y)) - ((b.y - a.y) * (px - a.x));
}

/// Whether edge a -> b of a positive triangle owns the pixel centres on it (rule 5): left edges,
/// and flat edges with the triangle above them. That is GL's top-left rule in its bottom-up window
/// coordinates, which render_opengl must match.
bool ownsCentresOn(const Corner& a, const Corner& b) {
    const std::int64_t dy = b.y - a.y;
    return dy < 0 || (dy == 0 && b.x < a.x);
}

class Canvas {
public:
    Canvas(std::uint32_t width, std::uint32_t height, float scale, GlyphSource glyphs,
           const SurfaceImages& surfaces)
        : m_width(width)
        , m_height(height)
        , m_scale(scale)
        , m_glyphs(glyphs)
        , m_surfaces(&surfaces)
        , m_pixels(static_cast<std::size_t>(width) * height)
        , m_clips{Box{.x0 = 0.0F,
                      .y0 = 0.0F,
                      .x1 = static_cast<float>(width),
                      .y1 = static_cast<float>(height)}} {}

    void draw(const DrawCommand& command) {
        std::visit([this](const auto& value) { drawCommand(value); }, command);
    }

    /// The first error a command hit (SPEC-0033 rule 7), if any.
    [[nodiscard]] const std::optional<Error>& error() const noexcept { return m_error; }

    void writeTo(Image& target) const {
        auto out = target.pixels().begin();
        for (const Premultiplied& pixel : m_pixels) {
            *out = toPixel(pixel);
            out = std::next(out);
        }
    }

private:
    void drawCommand(const render::FillRect& command) {
        const Box box = toPixels(command.rect, m_scale);
        fill(command.paint, box, box, [box](float x, float y) { return areaCoverage(box, x, y); });
    }

    void drawCommand(const render::FillRoundedRect& command) {
        const Box box = toPixels(command.rect, m_scale);
        const CornerRadii radii = scaled(command.radii, m_scale);
        const float softness = command.softness * m_scale;
        if (softness > 0.0F) {
            fill(command.paint, grown(box, 1.0F + (softness / 2.0F)),
                 solidBand(box, radii, softness + 1.0F),
                 [=](float x, float y) { return softCoverage(box, radii, softness, x, y); });
            return;
        }
        fill(command.paint, grown(box), solidBand(box, radii, 1.0F),
             [box, radii](float x, float y) { return roundedCoverage(box, radii, x, y); });
    }

    void drawCommand(const render::StrokeBorder& command) {
        const Box outer = toPixels(command.rect, m_scale);
        const CornerRadii outerRadii = scaled(command.radii, m_scale);
        const float width = command.width * m_scale;
        const Box inner{.x0 = outer.x0 + width,
                        .y0 = outer.y0 + width,
                        .x1 = outer.x1 - width,
                        .y1 = outer.y1 - width};
        const auto shrink = [width](float radius) { return std::max(0.0F, radius - width); };
        const CornerRadii innerRadii{.topLeft = shrink(outerRadii.topLeft),
                                     .topRight = shrink(outerRadii.topRight),
                                     .bottomRight = shrink(outerRadii.bottomRight),
                                     .bottomLeft = shrink(outerRadii.bottomLeft)};
        fill(command.paint, grown(outer), Box{}, [=](float x, float y) {
            return std::max(0.0F, roundedCoverage(outer, outerRadii, x, y) -
                                      roundedCoverage(inner, innerRadii, x, y));
        });
    }

    void drawCommand(const render::PushClip& command) {
        m_clips.push_back(intersect(m_clips.back(), toPixels(command.rect, m_scale)));
    }

    /// SPEC-0033 rules 3-5: each glyph at pixel size run.size x scale, its pen rounded to whole
    /// pixels, its coverage blended like a shape's.
    void drawCommand(const render::DrawGlyphRun& command) {
        if (m_glyphs.rasterizer == nullptr || m_glyphs.cache == nullptr) {
            m_error = Error{ErrorCode::Unavailable, "no FontRasterizer for glyph runs"};
            return;
        }
        const float pixelSize = command.run.size * m_scale;
        const float alpha = clampComponent(command.color.a);
        const Premultiplied source{.r = clampComponent(command.color.r) * alpha,
                                   .g = clampComponent(command.color.g) * alpha,
                                   .b = clampComponent(command.color.b) * alpha,
                                   .a = alpha};
        for (const render::ShapedGlyph& glyph : command.run.glyphs) {
            const Expected<const render::GlyphBitmap*> bitmap = m_glyphs.cache->lookup(
                *m_glyphs.rasterizer, render::fontOf(command.run, glyph), glyph.glyph, pixelSize);
            if (!bitmap) {
                m_error = bitmap.error();
                return;
            }
            const auto penX = std::lround((command.origin.x + glyph.position.x) * m_scale);
            const auto penY = std::lround((command.origin.y + glyph.position.y) * m_scale);
            drawBitmap(**bitmap, penX + (*bitmap)->left, penY - (*bitmap)->top, source);
        }
    }

    /// Each pixel of the rect shows the surface pixel its centre maps to, covered by area like a
    /// FillRect (DrawSurface).
    void drawCommand(const render::DrawSurface& command) {
        const auto found = m_surfaces->find(command.surface.value);
        if (found == m_surfaces->end()) {
            m_error = Error{ErrorCode::NotFound, "unknown surface"};
            return;
        }
        const Image& surface = found->second;
        const Box box = toPixels(command.rect, m_scale);
        const Box clip = m_clips.back();
        const Box area = intersect(box, clip);
        const Box part = surfacePart(command.view, surface);
        if (part.isEmpty() || area.isEmpty()) {
            return;
        }
        const Color tint = command.view.tint;
        const auto firstX = static_cast<std::uint32_t>(std::max(0.0F, std::floor(area.x0)));
        const auto firstY = static_cast<std::uint32_t>(std::max(0.0F, std::floor(area.y0)));
        const auto endX =
            static_cast<std::uint32_t>(std::min(static_cast<float>(m_width), std::ceil(area.x1)));
        const auto endY =
            static_cast<std::uint32_t>(std::min(static_cast<float>(m_height), std::ceil(area.y1)));
        for (std::uint32_t y = firstY; y < endY; ++y) {
            const auto py = static_cast<float>(y);
            const float atY =
                part.y0 + ((py + 0.5F - box.y0) / (box.y1 - box.y0) * (part.y1 - part.y0));
            for (std::uint32_t x = firstX; x < endX; ++x) {
                const auto px = static_cast<float>(x);
                const float amount = areaCoverage(box, px, py) * areaCoverage(clip, px, py);
                if (amount <= 0.0F) {
                    continue;
                }
                const float atX =
                    part.x0 + ((px + 0.5F - box.x0) / (box.x1 - box.x0) * (part.x1 - part.x0));
                const Premultiplied shown =
                    command.view.smooth
                        ? smoothTexel(surface, part, atX, atY)
                        : surfaceTexel(surface, part, std::floor(atX), std::floor(atY));
                blend(pixelAt(x, y),
                      Premultiplied{.r = shown.r * tint.r * tint.a,
                                    .g = shown.g * tint.g * tint.a,
                                    .b = shown.b * tint.b * tint.a,
                                    .a = shown.a * tint.a},
                      amount);
            }
        }
    }

    /// Each triangle covers the pixels whose centres it holds, by the coverage interpolated there
    /// (SPEC-0054 rule 5).
    void drawCommand(const render::FillMesh& command) {
        const render::Mesh& mesh = command.mesh;
        m_corners.clear();
        for (const render::MeshVertex& vertex : mesh.vertices) {
            const Point pixel = render::vertexPixel(mesh, vertex, m_scale);
            m_corners.push_back(Corner{.x = snap(pixel.x),
                                       .y = snap(pixel.y),
                                       .coverage = render::vertexCoverage(mesh, vertex, m_scale)});
        }
        for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            triangle(m_corners.at(mesh.indices.at(i)), m_corners.at(mesh.indices.at(i + 1)),
                     m_corners.at(mesh.indices.at(i + 2)), command.paint);
        }
    }

    void triangle(Corner a, Corner b, Corner c, const Paint& paint) {
        std::int64_t area = edgeFunction(a, b, c.x, c.y);
        if (area == 0) {
            return;
        }
        if (area < 0) {
            std::swap(b, c);
            area = -area;
        }
        const Box clip = m_clips.back();
        const auto pixelOf = [](std::int64_t subpixels) {
            return static_cast<float>(subpixels) / static_cast<float>(kSubpixels);
        };
        const Box bounds{.x0 = pixelOf(std::min({a.x, b.x, c.x})),
                         .y0 = pixelOf(std::min({a.y, b.y, c.y})),
                         .x1 = pixelOf(std::max({a.x, b.x, c.x})) + 1.0F,
                         .y1 = pixelOf(std::max({a.y, b.y, c.y})) + 1.0F};
        const Box region = intersect(bounds, clip);
        if (region.isEmpty()) {
            return;
        }
        const auto firstX = static_cast<std::uint32_t>(std::max(0.0F, std::floor(region.x0)));
        const auto firstY = static_cast<std::uint32_t>(std::max(0.0F, std::floor(region.y0)));
        const auto endX =
            static_cast<std::uint32_t>(std::min(static_cast<float>(m_width), std::ceil(region.x1)));
        const auto endY = static_cast<std::uint32_t>(
            std::min(static_cast<float>(m_height), std::ceil(region.y1)));
        const bool ownsA = ownsCentresOn(b, c);
        const bool ownsB = ownsCentresOn(c, a);
        const bool ownsC = ownsCentresOn(a, b);
        const auto inside = [](std::int64_t weight, bool owns) {
            return weight > 0 || (weight == 0 && owns);
        };
        const auto* color = std::get_if<Color>(&paint);
        const Premultiplied solid = color != nullptr ? premultipliedColor(*color) : Premultiplied{};
        const auto whole = static_cast<double>(area);
        for (std::uint32_t y = firstY; y < endY; ++y) {
            const std::int64_t cy = (static_cast<std::int64_t>(y) * kSubpixels) + (kSubpixels / 2);
            for (std::uint32_t x = firstX; x < endX; ++x) {
                const std::int64_t cx =
                    (static_cast<std::int64_t>(x) * kSubpixels) + (kSubpixels / 2);
                const std::int64_t wa = edgeFunction(b, c, cx, cy);
                const std::int64_t wb = edgeFunction(c, a, cx, cy);
                const std::int64_t wc = edgeFunction(a, b, cx, cy);
                if (!inside(wa, ownsA) || !inside(wb, ownsB) || !inside(wc, ownsC)) {
                    continue;
                }
                const auto coverage = static_cast<float>(((static_cast<double>(wa) * a.coverage) +
                                                          (static_cast<double>(wb) * b.coverage) +
                                                          (static_cast<double>(wc) * c.coverage)) /
                                                         whole);
                const auto px = static_cast<float>(x);
                const auto py = static_cast<float>(y);
                const float amount = coverage * areaCoverage(clip, px, py);
                if (amount > 0.0F) {
                    blend(pixelAt(x, y), color != nullptr ? solid : paintAt(paint, px, py), amount);
                }
            }
        }
    }

    /// Blends a gradient into `area` (already within the clip) pixel by pixel (SPEC-0054 rule 7).
    template <typename Coverage>
    void fillGradient(const Paint& paint, Box area, Coverage coverage) {
        const Box clip = m_clips.back();
        const auto firstX = static_cast<std::uint32_t>(std::max(0.0F, std::floor(area.x0)));
        const auto firstY = static_cast<std::uint32_t>(std::max(0.0F, std::floor(area.y0)));
        const auto endX =
            static_cast<std::uint32_t>(std::min(static_cast<float>(m_width), std::ceil(area.x1)));
        const auto endY =
            static_cast<std::uint32_t>(std::min(static_cast<float>(m_height), std::ceil(area.y1)));
        for (std::uint32_t y = firstY; y < endY; ++y) {
            const auto py = static_cast<float>(y);
            for (std::uint32_t x = firstX; x < endX; ++x) {
                const auto px = static_cast<float>(x);
                const float amount = coverage(px, py) * areaCoverage(clip, px, py);
                if (amount > 0.0F) {
                    blend(pixelAt(x, y), paintAt(paint, px, py), amount);
                }
            }
        }
    }

    /// The paint at pixel (x, y)'s centre, premultiplied.
    [[nodiscard]] Premultiplied paintAt(const Paint& paint, float x, float y) const {
        return premultipliedColor(
            render::paintAt(paint, Point{.x = (x + 0.5F) / m_scale, .y = (y + 0.5F) / m_scale}));
    }

    static Premultiplied premultipliedColor(Color color) {
        const float alpha = clampComponent(color.a);
        return Premultiplied{.r = clampComponent(color.r) * alpha,
                             .g = clampComponent(color.g) * alpha,
                             .b = clampComponent(color.b) * alpha,
                             .a = alpha};
    }

    void drawCommand(const render::PopClip& /*command*/) {
        if (m_clips.size() > 1) {
            m_clips.pop_back();
        }
    }

    /// Blends `source` through `bitmap`'s coverage, or `bitmap`'s own colours at `source`'s alpha,
    /// with its top-left pixel at (left, top), within the target and the clip (SPEC-0033 rule 5).
    void drawBitmap(const render::GlyphBitmap& bitmap, long left, long top, Premultiplied source) {
        const Box clip = m_clips.back();
        for (std::uint32_t row = 0; row < bitmap.height; ++row) {
            const long y = top + static_cast<long>(row);
            if (y < 0 || std::cmp_greater_equal(y, m_height)) {
                continue;
            }
            for (std::uint32_t column = 0; column < bitmap.width; ++column) {
                const long x = left + static_cast<long>(column);
                if (x < 0 || std::cmp_greater_equal(x, m_width)) {
                    continue;
                }
                const std::size_t index = (static_cast<std::size_t>(row) * bitmap.width) + column;
                const float inside =
                    areaCoverage(clip, static_cast<float>(x), static_cast<float>(y));
                const bool colored = !bitmap.colors.empty();
                const float amount =
                    inside *
                    (colored ? source.a : static_cast<float>(bitmap.coverage.at(index)) / 255.0F);
                if (amount > 0.0F) {
                    blend(pixelAt(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)),
                          colored ? premultiplied(bitmap.colors.at(index)) : source, amount);
                }
            }
        }
    }

    /// The part of `surface` that `view` shows, in its pixels (SurfaceView::part).
    static Box surfacePart(const render::SurfaceView& view, const Image& surface) {
        const Box whole{.x0 = 0.0F,
                        .y0 = 0.0F,
                        .x1 = static_cast<float>(surface.width()),
                        .y1 = static_cast<float>(surface.height())};
        if (view.part.size.width <= 0.0F || view.part.size.height <= 0.0F) {
            return whole;
        }
        return intersect(whole, toPixels(view.part, 1.0F));
    }

    /// The surface's pixel (x, y), or the nearest one inside `part` (DrawSurface).
    static Premultiplied surfaceTexel(const Image& surface, Box part, float x, float y) {
        const float column = std::clamp(x, std::floor(part.x0), std::ceil(part.x1) - 1.0F);
        const float row = std::clamp(y, std::floor(part.y0), std::ceil(part.y1) - 1.0F);
        return premultiplied(
            surface.pixel(static_cast<std::uint32_t>(column), static_cast<std::uint32_t>(row))
                .value_or(Pixel{}));
    }

    /// The four pixels around (x, y), weighted by how near their centres are.
    static Premultiplied smoothTexel(const Image& surface, Box part, float x, float y) {
        const float left = std::floor(x - 0.5F);
        const float top = std::floor(y - 0.5F);
        const float shareX = x - 0.5F - left;
        const float shareY = y - 0.5F - top;
        const auto mix = [](Premultiplied a, Premultiplied b, float share) {
            return Premultiplied{.r = std::lerp(a.r, b.r, share),
                                 .g = std::lerp(a.g, b.g, share),
                                 .b = std::lerp(a.b, b.b, share),
                                 .a = std::lerp(a.a, b.a, share)};
        };
        return mix(mix(surfaceTexel(surface, part, left, top),
                       surfaceTexel(surface, part, left + 1.0F, top), shareX),
                   mix(surfaceTexel(surface, part, left, top + 1.0F),
                       surfaceTexel(surface, part, left + 1.0F, top + 1.0F), shareX),
                   shareY);
    }

    /// A straight-alpha 8-bit pixel as premultiplied floats.
    static Premultiplied premultiplied(Pixel pixel) {
        const float alpha = static_cast<float>(pixel.a) / 255.0F;
        return Premultiplied{.r = static_cast<float>(pixel.r) / 255.0F * alpha,
                             .g = static_cast<float>(pixel.g) / 255.0F * alpha,
                             .b = static_cast<float>(pixel.b) / 255.0F * alpha,
                             .a = alpha};
    }

    /// The box grown by `by` pixels on each side, for distance-based coverage ramps.
    static Box grown(Box box, float by = 1.0F) {
        return Box{.x0 = box.x0 - by, .y0 = box.y0 - by, .x1 = box.x1 + by, .y1 = box.y1 + by};
    }

    /// Blends `paint` into every pixel of `bounds` (within the clip) with the given coverage. The
    /// caller guarantees a coverage of exactly 1 for every pixel whose square lies inside `solid`;
    /// such pixels that are also wholly inside the clip skip both coverage computations. The result
    /// is the same, only faster: most of a large shape is its interior.
    template <typename Coverage>
    void fill(const Paint& paint, Box bounds, Box solid, Coverage coverage) {
        const Box clip = m_clips.back();
        const Box area = intersect(bounds, clip);
        if (area.isEmpty()) {
            return;
        }
        const auto* color = std::get_if<Color>(&paint);
        if (color == nullptr) {
            fillGradient(paint, area, coverage);
            return;
        }
        const float alpha = clampComponent(color->a);
        const Premultiplied source{.r = clampComponent(color->r) * alpha,
                                   .g = clampComponent(color->g) * alpha,
                                   .b = clampComponent(color->b) * alpha,
                                   .a = alpha};
        const auto firstX = static_cast<std::uint32_t>(std::max(0.0F, std::floor(area.x0)));
        const auto firstY = static_cast<std::uint32_t>(std::max(0.0F, std::floor(area.y0)));
        const auto endX =
            static_cast<std::uint32_t>(std::min(static_cast<float>(m_width), std::ceil(area.x1)));
        const auto endY =
            static_cast<std::uint32_t>(std::min(static_cast<float>(m_height), std::ceil(area.y1)));
        // Whole pixels inside both `solid` and the clip: columns [solidX0, solidX1), rows
        // [solidY0, solidY1); empty when there are none.
        const Box inner = intersect(solid, clip);
        const bool hasInner = !inner.isEmpty();
        const std::uint32_t solidX0 = hasInner ? toIndex(std::ceil(inner.x0), firstX, endX) : endX;
        const std::uint32_t solidX1 =
            hasInner ? toIndex(std::floor(inner.x1), solidX0, endX) : endX;
        const std::uint32_t solidY0 = hasInner ? toIndex(std::ceil(inner.y0), firstY, endY) : endY;
        const std::uint32_t solidY1 =
            hasInner ? toIndex(std::floor(inner.y1), solidY0, endY) : endY;
        const auto blendEdge = [&](std::uint32_t y, std::uint32_t fromX, std::uint32_t toX) {
            const auto py = static_cast<float>(y);
            for (std::uint32_t x = fromX; x < toX; ++x) {
                const auto px = static_cast<float>(x);
                const float amount = coverage(px, py) * areaCoverage(clip, px, py);
                if (amount > 0.0F) {
                    blend(pixelAt(x, y), source, amount);
                }
            }
        };
        for (std::uint32_t y = firstY; y < endY; ++y) {
            if (y < solidY0 || y >= solidY1 || solidX0 == solidX1) {
                blendEdge(y, firstX, endX);
                continue;
            }
            blendEdge(y, firstX, solidX0);
            const auto row =
                std::next(m_pixels.begin(),
                          static_cast<std::ptrdiff_t>(static_cast<std::size_t>(y) * m_width));
            const auto from = std::next(row, static_cast<std::ptrdiff_t>(solidX0));
            const auto to = std::next(row, static_cast<std::ptrdiff_t>(solidX1));
            if (source.a == 1.0F) {
                std::fill(from, to, source); // what blend() gives at full coverage and opacity
            } else {
                for (auto pixel = from; pixel != to; ++pixel) {
                    blend(*pixel, source, 1.0F);
                }
            }
            blendEdge(y, solidX1, endX);
        }
    }

    /// Source-over in premultiplied form (rule 5).
    static void blend(Premultiplied& target, Premultiplied source, float amount) {
        const float keep = 1.0F - (source.a * amount);
        target.r = (source.r * amount) + (target.r * keep);
        target.g = (source.g * amount) + (target.g * keep);
        target.b = (source.b * amount) + (target.b * keep);
        target.a = (source.a * amount) + (target.a * keep);
    }

    Premultiplied& pixelAt(std::uint32_t x, std::uint32_t y) {
        const auto index = static_cast<std::ptrdiff_t>((static_cast<std::size_t>(y) * m_width) + x);
        return *std::next(m_pixels.begin(), index);
    }

    static std::uint8_t toByte(float value) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
    }

    static Pixel toPixel(Premultiplied pixel) {
        if (pixel.a <= 0.0F) {
            return Pixel{};
        }
        return Pixel{.r = toByte(pixel.r / pixel.a),
                     .g = toByte(pixel.g / pixel.a),
                     .b = toByte(pixel.b / pixel.a),
                     .a = toByte(pixel.a)};
    }

    std::uint32_t m_width;
    std::uint32_t m_height;
    float m_scale;
    GlyphSource m_glyphs;
    const SurfaceImages* m_surfaces;
    std::optional<Error> m_error;
    std::vector<Premultiplied> m_pixels;
    std::vector<Box> m_clips;      ///< The first entry is the whole target.
    std::vector<Corner> m_corners; ///< The current mesh's vertices, reused between meshes.
};

} // namespace

Expected<void> rasterize(const render::DrawList& frame, float scale, render::Image& target,
                         GlyphSource glyphs, const SurfaceImages& surfaces) {
    Canvas canvas{target.width(), target.height(), scale, glyphs, surfaces};
    for (const DrawCommand& command : frame.commands()) {
        canvas.draw(command);
        if (canvas.error()) {
            return std::unexpected(*canvas.error());
        }
    }
    canvas.writeTo(target);
    return {};
}

} // namespace coil::render_software::detail
