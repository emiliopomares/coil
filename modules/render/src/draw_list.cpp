#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/text.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <ranges>
#include <span>
#include <utility>
#include <variant>

namespace coil::render {

namespace {

void fadePaint(Paint& paint, float opacity) {
    std::visit(
        [opacity](auto& value) {
            if constexpr (requires { value.stops; }) {
                for (auto& stop : value.stops) {
                    stop.color.a *= opacity;
                }
            } else {
                value.a *= opacity;
            }
        },
        paint);
}

/// A scale seen from a point, then a move.
struct Scaling {
    float factor = 1.0F;
    Point fixed;
    Point offset;

    [[nodiscard]] Point operator()(Point point) const {
        return {.x = fixed.x + ((point.x - fixed.x) * factor) + offset.x,
                .y = fixed.y + ((point.y - fixed.y) * factor) + offset.y};
    }

    [[nodiscard]] Rect operator()(Rect rect) const {
        return {.origin = (*this)(rect.origin),
                .size = {.width = rect.size.width * factor, .height = rect.size.height * factor}};
    }
};

void scalePaint(Paint& paint, const Scaling& by) {
    if (auto* const linear = std::get_if<LinearGradient>(&paint)) {
        linear->start = by(linear->start);
        linear->end = by(linear->end);
    } else if (auto* const radial = std::get_if<RadialGradient>(&paint)) {
        radial->center = by(radial->center);
        radial->radius *= by.factor;
    } else if (auto* const sweep = std::get_if<SweepGradient>(&paint)) {
        sweep->center = by(sweep->center);
    }
}

void scaleRadii(CornerRadii& radii, float factor) {
    radii.topLeft *= factor;
    radii.topRight *= factor;
    radii.bottomRight *= factor;
    radii.bottomLeft *= factor;
}

void scaleRun(DrawGlyphRun& text, const Scaling& by) {
    text.origin = by(text.origin);
    text.run.size *= by.factor;
    text.run.advance *= by.factor;
    for (ShapedGlyph& glyph : text.run.glyphs) {
        glyph.position.x *= by.factor;
        glyph.position.y *= by.factor;
    }
}

void scaleMesh(Mesh& mesh, const Scaling& by) {
    mesh.halfWidth *= by.factor; // The offsets of the corners are in pixels, or multiply this.
    for (MeshVertex& vertex : mesh.vertices) {
        vertex.position = by(vertex.position);
    }
}

/// Applies `by` to `commands`.
void transformAll(std::span<DrawCommand> commands, const Scaling& by) {
    for (DrawCommand& command : commands) {
        std::visit(
            [&by](auto& drawn) {
                if constexpr (requires { drawn.rect; }) {
                    drawn.rect = by(drawn.rect);
                }
                if constexpr (requires { drawn.paint; }) {
                    scalePaint(drawn.paint, by);
                }
                if constexpr (requires { drawn.radii; }) {
                    scaleRadii(drawn.radii, by.factor);
                }
                if constexpr (requires { drawn.softness; }) {
                    drawn.softness *= by.factor;
                }
                if constexpr (requires { drawn.width; }) {
                    drawn.width *= by.factor;
                }
                if constexpr (requires { drawn.run; }) {
                    scaleRun(drawn, by);
                }
                if constexpr (requires { drawn.mesh; }) {
                    scaleMesh(drawn.mesh, by);
                }
            },
            command);
    }
}

} // namespace

void DrawList::append(DrawCommand command) {
    m_commands.push_back(std::move(command));
}

void DrawList::fade(std::size_t first, float opacity) {
    for (DrawCommand& command : m_commands | std::views::drop(first)) {
        std::visit(
            [opacity](auto& drawn) {
                if constexpr (requires { drawn.paint; }) {
                    fadePaint(drawn.paint, opacity);
                } else if constexpr (requires { drawn.color; }) {
                    drawn.color.a *= opacity;
                } else if constexpr (requires { drawn.view; }) {
                    drawn.view.tint.a *= opacity;
                }
            },
            command);
    }
}

void DrawList::scale(std::size_t first, float factor, Point fixed) {
    COIL_EXPECTS(std::isfinite(factor) && factor > 0.0F);
    transformAll(std::span{m_commands}.subspan(std::min(first, m_commands.size())),
                 Scaling{.factor = factor, .fixed = fixed, .offset = {}});
}

void DrawList::translate(std::size_t first, Point by) {
    transformAll(std::span{m_commands}.subspan(std::min(first, m_commands.size())),
                 Scaling{.factor = 1.0F, .fixed = {}, .offset = by});
}

} // namespace coil::render
