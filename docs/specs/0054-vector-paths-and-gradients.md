# SPEC-0054: Vector paths as tessellated meshes; gradient fills in every backend

| Field | Value |
|-------|-------|
| Status | Approved |
| Author | Claude (for Emilio Pomares) |
| Date | 2026-12-13 |
| Module(s) | `coil::render`, with `render_software` and `render_opengl` implementing it |
| Epic | — |
| Related ADRs | ADR-0009 (Amendments 2 and 4), ADR-0020 |
| Depends on | SPEC-0019, SPEC-0021 |

> **Scope Gate checklist.**
> - [x] One concern, explainable in two sentences
> - [x] Every acceptance criterion is checkable by an automated test
> - [x] ≤ 8 acceptance criteria
> - [x] Touches `render` plus the two backends. Every backend must draw every primitive (ADR-0009
>   Amendment 2), so the backends cannot be split from the primitive. The approach (tessellate in
>   `render`) was chosen by the user on 2026-12-13 (ADR-0009 Amendment 4).
> - [x] Out-of-scope section is filled in
> - [x] Open Questions section is empty

---

## 1. Problem / Motivation
Widgets cannot draw curves. Charts, wires, colour wheels, playheads and icons need lines, Béziers,
circles and gradients. Gradient paints exist in the vocabulary, but neither backend draws them.

## 2. Scope
- `Path`: move, line, quadratic and cubic Bézier, arc and close, plus helpers for rectangles, rounded
  rectangles, ellipses, circles and polygons.
- `StrokeStyle`: width, cap (butt, round, square), join (miter, round, bevel), miter limit, dashes and
  dash offset.
- Tessellation in `render`:
  - `tessellateFill(path, rule)` and `tessellateStroke(path, style)` return a `Mesh`.
  - A `Mesh` holds vertices with anti-aliasing offsets, triangle indices and a half-width.
- A new `DrawList` command, `FillMesh{mesh, paint}`.
- `Painter::fillPath`, `Painter::strokePath` and `Painter::fillMesh`.
- Both backends draw `FillMesh`, and both draw gradient paints on rectangles, rounded rectangles,
  borders and meshes.

## 3. Out of Scope
- Transforms, clipping to a path, images or textures on meshes, per-vertex colours.
- Caching tessellated meshes across frames.
- Gradients on glyph runs; they keep a solid colour.
- Exact-area anti-aliasing of filled paths (see rule 6).

## 4. Behavior Specification

### 4.1 Public API
```cpp
// modules/render/include/coil/render/path.hpp
namespace coil::render {
enum class FillRule : std::uint8_t { NonZero, EvenOdd };
enum class LineCap : std::uint8_t { Butt, Round, Square };
enum class LineJoin : std::uint8_t { Miter, Round, Bevel };
struct StrokeStyle {
    float width = 1.0F;
    LineCap cap = LineCap::Butt;
    LineJoin join = LineJoin::Miter;
    float miterLimit = 4.0F;
    std::vector<float> dashes;   // on, off, on, off... in DIPs; empty = solid
    float dashOffset = 0.0F;
};
enum class PathVerb : std::uint8_t { Move, Line, Quad, Cubic, Close };
class Path {
public:
    Path& moveTo(Point to);
    Path& lineTo(Point to);
    Path& quadTo(Point control, Point to);
    Path& cubicTo(Point control1, Point control2, Point to);
    /// A circular arc around `center` from `startAngle`, sweeping `sweepAngle` (radians, clockwise
    /// on screen). It is joined to the current point by a line, or starts a sub-path.
    Path& arc(Point center, float radius, float startAngle, float sweepAngle);
    Path& close();
    Path& addRect(Rect rect);
    Path& addRoundedRect(Rect rect, CornerRadii radii);
    Path& addEllipse(Rect bounds);
    Path& addCircle(Point center, float radius);
    Path& addPolygon(std::span<const Point> points, bool closed);
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] bool isFinite() const noexcept;
    [[nodiscard]] std::span<const PathVerb> verbs() const noexcept;
    [[nodiscard]] std::span<const Point> points() const noexcept;
};
}

// modules/render/include/coil/render/mesh.hpp
namespace coil::render {
struct MeshVertex {
    Point position;        // DIPs
    Point coreOffset;      // times the core half-width in pixels
    Point fringeOffset;    // pixels
    float coverage = 1.0F; // 0 or 1 before the hairline factor
};
struct Mesh {
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices;  // three per triangle
    float halfWidth = 0.0F;              // a stroke's half width in DIPs; 0 for fills
};
inline constexpr float kDefaultTolerance = 0.05F;
[[nodiscard]] Mesh tessellateFill(const Path& path, FillRule rule, float tolerance = kDefaultTolerance);
[[nodiscard]] Mesh tessellateStroke(const Path& path, const StrokeStyle& style, float tolerance = kDefaultTolerance);
[[nodiscard]] Point vertexPixel(const Mesh& mesh, const MeshVertex& vertex, float scale);
[[nodiscard]] float vertexCoverage(const Mesh& mesh, const MeshVertex& vertex, float scale);
[[nodiscard]] Color paintAt(const Paint& paint, Point point);   // straight alpha, point in DIPs
}

// draw_list.hpp: new command
struct FillMesh { Mesh mesh; Paint paint; };
// painter.hpp
void fillPath(const Path& path, const Paint& paint, FillRule rule = FillRule::NonZero);
void strokePath(const Path& path, const StrokeStyle& style, const Paint& paint);
void fillMesh(Mesh mesh, const Paint& paint);
```

### 4.2 Behavioral rules
1. **Flattening.** Curves and arcs are replaced by line segments that stay within `tolerance` DIPs of
   them.
2. **Fill.**
   - Every sub-path is closed implicitly.
   - `tessellateFill` covers exactly the points inside the path under the given fill rule, with
     coverage 1. Self-intersections and holes are allowed.
3. **Stroke.**
   - The stroke covers the points within `width / 2` of the path, with the caps and joins asked for.
   - A miter longer than `miterLimit × width / 2` becomes a bevel.
   - Dashes split the path into dash pieces along its length, starting `dashOffset` into the
     pattern. Each piece gets caps.
   - A pattern with an odd count is repeated once, so it becomes even. A pattern whose sum is not
     positive draws the path solid.
4. **Mesh resolution.** A backend at `scale` pixels per DIP places vertex `v` at
   `v.position × scale + v.coreOffset × core + v.fringeOffset`.
   - `core` is `max(halfWidth × scale − 0.5, 0)` for strokes and 0 for fills.
   - The vertex's coverage is `v.coverage × min(1, 2 × halfWidth × scale)` for strokes, and
     `v.coverage` for fills.
5. **Rasterization (both backends).**
   - Vertices are snapped to 1/256 pixel.
   - A pixel belongs to a triangle when its centre is inside the triangle. Centres on an edge belong
     to it under GL's top-left rule in GL's bottom-up window coordinates: in Coil's top-down
     coordinates, left edges and bottom edges.
   - Its coverage is the vertices' coverage interpolated linearly at the centre, times the clip's
     area coverage.
   - Blending is premultiplied source-over, as for every shape.
6. **Anti-aliasing.**
   - A fill's outline has an outward one-pixel fringe, with coverage going from 1 at the outline to
     0 one pixel outside it.
   - A stroke has a one-pixel fringe on each side of its core, so its total coverage across its
     width equals `width × scale`.
7. **Gradients.**
   - A pixel's colour is the paint evaluated at its centre, in DIPs.
   - Linear: `t` is the projection onto start→end. Radial: `t` is the distance from the centre over
     the radius. Sweep: `t` is the clockwise angle from `startAngle` over one full turn.
   - `t` is clamped to [0, 1]. The colour is interpolated between the two surrounding stops in
     premultiplied form. At equal offsets, the later stop wins.
   - A linear gradient whose start equals its end uses `t = 0`.
8. **Painter.**
   - `fillPath`, `strokePath` and `fillMesh` record nothing for an empty or non-finite path or mesh,
     a mesh with an index out of range or an index count that is not a multiple of 3, or a stroke
     width that is not finite or not positive.
   - A path that tessellates to no triangles also records nothing.

### 4.3 Error handling and edge cases
| Condition | Result |
|-----------|--------|
| A path with a non-finite point | `fillPath` and `strokePath` record nothing (rule 8) |
| `lineTo`, `quadTo` or `cubicTo` with no open sub-path | Starts one at the last closed sub-path's start, or at (0, 0) if there is none |
| A sub-path with fewer than 2 distinct points | Fills nothing. A stroke with round or square caps draws a dot; with butt caps, nothing |
| `arc` with a radius that is not positive or not finite | The arc is ignored |
| Zero-length segments | Dropped before stroking |

### 4.4 Threading and lifetime
`Path`, `Mesh` and `StrokeStyle` are plain values. Tessellation is pure and may run on any thread.
`Painter` keeps its UI-thread rules (ADR-0010).

### 4.6 Automation and agent exposure
None: this spec adds drawing primitives, not widgets.

## 5. Acceptance Criteria
- **AC-1** — Given a self-intersecting star, a square with a hole and overlapping circles, when they
  are filled with each fill rule, then sampled points report coverage 1 inside and 0 outside, by that
  rule.
- **AC-2** — Given an open polyline, when it is stroked with each cap and join, then points within
  half the width are covered, points past a butt end are not, points past a square or round end are,
  and a miter over the limit is cut to a bevel.
- **AC-3** — Given a dash pattern and offset, when a line is stroked, then covered and uncovered
  stretches alternate at the pattern's lengths.
- **AC-4** — Given a mesh, when it is resolved at scales 1 and 2, then vertex pixels and coverage
  follow rule 4, including hairlines thinner than a pixel.
- **AC-5** — Given filled and stroked paths, when `render_software` draws them, then pixels inside
  are the paint's colour, pixels far outside are untouched, and the edges ramp.
- **AC-6** — Given linear, radial and sweep gradients on a rectangle and a mesh, when
  `render_software` draws them, then each pixel matches `paintAt` at its centre.
- **AC-7** — Given scenes with paths, strokes and gradients at scales 1 and 2, when `render_opengl`
  draws them, then every pixel is within 1 per channel of `render_software`.
- **AC-8** — Given `Painter`, when it gets degenerate input (rule 8), then nothing is recorded; given
  valid input, then one `FillMesh` is recorded.

## 6. Test Plan
| AC | Test | Type | Notes |
|----|------|------|-------|
| AC-1 | `Tessellate.AC1_*` | unit | Point-in-mesh sampling at coverage-1 vertices |
| AC-2 | `Tessellate.AC2_*` | unit | |
| AC-3 | `Tessellate.AC3_*` | unit | |
| AC-4 | `Mesh.AC4_*` | unit | |
| AC-5 | `SoftwareMesh.AC5_*` | unit | Software backend through the contract helpers |
| AC-6 | `SoftwareGradient.AC6_*` | unit | |
| AC-7 | `OpenGlParity.Paths*`, `OpenGlParity.Gradients*` | integration | Real GL context |
| AC-8 | `Painter.AC8_*` | unit | |

## 7. Non-Functional Requirements
- Tessellating a 256-point closed polyline (a histogram outline) on the reference Mac, measured on
  2026-12-13:
  - optimised (-O2): about 0.13 ms to fill it and 0.05 ms to stroke it;
  - Debug: about 2 ms to fill and 1 ms to stroke.

  Widgets should rebuild such paths only when their data changes. Caching meshes is out of scope.
- ABI impact: the `DrawCommand` variant gains an alternative. Plugins are rebuilt with the same
  toolchain (ADR-0011).

## 8. Architectural Impact
- Modules touched: `render` (new public headers `path.hpp` and `mesh.hpp`), `render_software`,
  `render_opengl`.
- No new dependencies or layering edges.

## 9. Open Questions
-

## 12. Change Log
| Date | Change | Approved by |
|------|--------|-------------|
| 2026-12-13 | Spec created. The user chose tessellation in `render` ("implement A") for the vector work and the video editor example. | Emilio Pomares |
