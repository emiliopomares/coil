#pragma once

#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/path.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text.hpp>

#include <cstddef>

namespace coil::render {

/// Records drawing into a DrawList (ADR-0009). Never fails: degenerate input is normalized or
/// skipped, and clips are always balanced. Must not outlive its DrawList. Not copyable or movable.
class Painter {
public:
    explicit Painter(DrawList& target) noexcept
        : m_target(&target) {}

    /// Records a PopClip for every clip still open.
    ~Painter();
    Painter(const Painter&) = delete;
    Painter& operator=(const Painter&) = delete;
    Painter(Painter&&) = delete;
    Painter& operator=(Painter&&) = delete;

    /// Skipped if `rect` is empty, negative or not finite.
    void fillRect(Rect rect, const Paint& paint);
    /// Skipped like fillRect. Negative or NaN radii become 0; each radius is limited to half the
    /// rect's smaller side.
    void fillRoundedRect(Rect rect, CornerRadii radii, const Paint& paint);
    /// A border inside `rect`. Skipped like fillRect, or if `width` is not finite or <= 0; radii as
    /// in fillRoundedRect; `width` limited to half the rect's smaller side.
    void strokeBorder(Rect rect, CornerRadii radii, float width, const Paint& paint);
    /// Clips to `rect` (an empty rect at its origin if `rect` is degenerate) until popClip().
    void pushClip(Rect rect);
    /// Ends the most recent clip; ignored when no clip is open.
    void popClip();
    /// Records a DrawGlyphRun (a copy of `run`). Skipped if `run` has no glyphs, its size is not
    /// finite and > 0, or `origin` is not finite.
    void drawGlyphRun(Point origin, const ShapedRun& run, Color color);
    /// Records a DrawSurface. Skipped like fillRect, or if `view` is not finite.
    void drawSurface(Rect rect, SurfaceId surface, const SurfaceView& view = {});
    /// Draws a frame-like surface of `size` pixels so that its corners keep their shape: `borders`
    /// (surface pixels) cut it in nine, corners show at `borderScale` DIPs per surface pixel, edges
    /// stretch along their side and the middle stretches both ways. Borders that do not fit in
    /// `rect` shrink together. `view.part` is not used. Skipped like drawSurface.
    void drawNineSlice(Rect rect, SurfaceId surface, SurfaceSize size, Insets borders,
                       float borderScale = 1.0F, const SurfaceView& view = {});

    /// Fills `path` under `rule` (SPEC-0054). Skipped if the path is empty or not finite, or
    /// covers nothing.
    void fillPath(const Path& path, const Paint& paint, FillRule rule = FillRule::NonZero);
    /// Strokes `path` with `style`. Skipped like fillPath, or if the width is not finite or <= 0.
    void strokePath(const Path& path, const StrokeStyle& style, const Paint& paint);
    /// Records `mesh` as given. Skipped if it has no triangles, an index count that is not a
    /// multiple of 3, an index out of range, or a value that is not finite (or a negative half
    /// width).
    void fillMesh(Mesh mesh, const Paint& paint);

    /// Number of clips currently open.
    [[nodiscard]] std::size_t clipDepth() const noexcept { return m_clipDepth; }

private:
    DrawList* m_target;
    std::size_t m_clipDepth = 0;
};

} // namespace coil::render
