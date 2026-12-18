#pragma once

#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>

#include <cstddef>
#include <span>
#include <variant>
#include <vector>

namespace coil::render {

/// Radius of each corner of a rounded rectangle, in DIPs.
struct CornerRadii {
    float topLeft = 0.0F;
    float topRight = 0.0F;
    float bottomRight = 0.0F;
    float bottomLeft = 0.0F;

    /// The same radius on every corner.
    [[nodiscard]] static constexpr CornerRadii all(float radius) noexcept {
        return {.topLeft = radius, .topRight = radius, .bottomRight = radius, .bottomLeft = radius};
    }

    friend constexpr bool operator==(CornerRadii, CornerRadii) = default;
};

/// Fills `rect` with `paint`.
struct FillRect {
    Rect rect;
    Paint paint;

    friend bool operator==(const FillRect&, const FillRect&) = default;
};

/// Fills `rect` with rounded corners. With a `softness` the outline is blurred: the paint goes from
/// full to nothing over that many DIPs, half of them inside the outline and half outside.
struct FillRoundedRect {
    Rect rect;
    CornerRadii radii;
    Paint paint;
    float softness = 0.0F;

    friend bool operator==(const FillRoundedRect&, const FillRoundedRect&) = default;
};

/// A border of `width` drawn inside `rect` (its outer edge is the rect's edge).
struct StrokeBorder {
    Rect rect;
    CornerRadii radii;
    float width = 0.0F;
    Paint paint;

    friend bool operator==(const StrokeBorder&, const StrokeBorder&) = default;
};

/// Intersects the current clip with `rect` until the matching PopClip.
struct PushClip {
    Rect rect;

    friend constexpr bool operator==(PushClip, PushClip) = default;
};

/// Ends the most recent PushClip.
struct PopClip {
    friend constexpr bool operator==(PopClip, PopClip) = default;
};

/// Draws `run`'s glyphs in `color`: glyph i is drawn with its pen at `origin + glyphs[i].position`.
/// `origin` is the start of the baseline, in DIPs (ADR-0009, SPEC-0033).
struct DrawGlyphRun {
    Point origin;
    ShapedRun run;
    Color color;

    friend bool operator==(const DrawGlyphRun&, const DrawGlyphRun&) = default;
};

/// Which part of a surface to show, and how. The default is all of it, as it is.
struct SurfaceView {
    /// In surface pixels, from its top-left corner; cut to the surface. An empty part means the
    /// whole surface.
    Rect part;
    /// Multiplies every component of every pixel: white leaves them as they are, white with an
    /// alpha of 0.5 makes the surface half as opaque.
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
    /// Mix the four nearest pixels, for pictures shown larger or a little smaller than they are.
    /// Otherwise the nearest one shows.
    bool smooth = false;

    friend constexpr bool operator==(const SurfaceView&, const SurfaceView&) = default;
};

/// Shows `view.part` of surface `surface` stretched over `rect` (ADR-0009 GpuSurface, ADR-0020
/// slice 5). Pixel (x, y) of the target, if inside `rect` scaled to pixels, maps to
/// part.left + (x + 0.5 - left) / width * part.width in the surface (likewise for y), and shows the
/// surface pixel that holds that point, or with `view.smooth` a mix of the four whose centres are
/// nearest, alpha included; pixels outside the part are never used. Edges are covered by area like
/// FillRect. The surface's pixels are straight-alpha sRGB, blended source-over. An empty surface
/// draws nothing.
struct DrawSurface {
    Rect rect;
    SurfaceId surface;
    SurfaceView view{};

    friend constexpr bool operator==(const DrawSurface&, const DrawSurface&) = default;
};

/// Fills `mesh`'s triangles with `paint` (SPEC-0054): each vertex resolved by vertexPixel and
/// vertexCoverage at the target's scale, coverage interpolated across each triangle.
struct FillMesh {
    Mesh mesh;
    Paint paint;

    friend bool operator==(const FillMesh&, const FillMesh&) = default;
};

/// One recorded drawing operation (ADR-0009).
using DrawCommand = std::variant<FillRect, FillRoundedRect, StrokeBorder, PushClip, PopClip,
                                 DrawGlyphRun, DrawSurface, FillMesh>;

/// Recorded drawing, in painting order. Plain data: copyable, movable, comparable.
class DrawList {
public:
    [[nodiscard]] std::span<const DrawCommand> commands() const noexcept { return m_commands; }

    [[nodiscard]] bool empty() const noexcept { return m_commands.empty(); }

    void clear() noexcept { m_commands.clear(); }

    /// Records `command` as given (Painter normalizes before appending).
    void append(DrawCommand command);

    /// Multiplies the alpha of every colour and surface recorded from command `first` on by
    /// `opacity`. Each command fades by itself: where they overlap, what is under shows through.
    void fade(std::size_t first, float opacity);

    /// Makes everything recorded from command `first` on `factor` times as large, seen from
    /// `fixed`, which stays where it is. Text is drawn at its new size, so it stays sharp.
    /// Precondition: `factor` is finite and above 0.
    void scale(std::size_t first, float factor, Point fixed);

    /// Moves everything recorded from command `first` on by `by`.
    void translate(std::size_t first, Point by);

    friend bool operator==(const DrawList&, const DrawList&) = default;

private:
    std::vector<DrawCommand> m_commands;
};

} // namespace coil::render
