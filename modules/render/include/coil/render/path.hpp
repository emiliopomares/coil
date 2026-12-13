#pragma once

#include <coil/foundation/geometry.hpp>
#include <coil/render/draw_list.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace coil::render {

/// Which points a filled path covers where its outlines overlap (SPEC-0054).
enum class FillRule : std::uint8_t {
    NonZero, ///< Points the outlines wind around a non-zero number of times.
    EvenOdd, ///< Points inside an odd number of outlines.
};

/// How an open end of a stroke is drawn.
enum class LineCap : std::uint8_t {
    Butt,   ///< Ends exactly at the end point.
    Round,  ///< A half circle past the end point.
    Square, ///< Half the width past the end point.
};

/// How a stroke turns a corner.
enum class LineJoin : std::uint8_t {
    Miter, ///< A sharp corner, cut to a bevel past the miter limit.
    Round, ///< A rounded corner.
    Bevel, ///< A straight cut across the corner.
};

/// How a path is stroked (SPEC-0054 rule 3).
struct StrokeStyle {
    float width = 1.0F; ///< DIPs.
    LineCap cap = LineCap::Butt;
    LineJoin join = LineJoin::Miter;
    /// Longest miter, as a multiple of half the width, before it becomes a bevel.
    float miterLimit = 4.0F;
    /// On and off lengths in DIPs, alternating; empty draws the path solid.
    std::vector<float> dashes;
    float dashOffset = 0.0F; ///< How far into the dash pattern the path starts, in DIPs.

    friend bool operator==(const StrokeStyle&, const StrokeStyle&) = default;
};

/// One step of a path; each takes its points, in order, from Path::points().
enum class PathVerb : std::uint8_t {
    Move,  ///< One point: starts a sub-path.
    Line,  ///< One point: a line to it.
    Quad,  ///< Two points: a control point and the end.
    Cubic, ///< Three points: two control points and the end.
    Close, ///< No points: a line back to the sub-path's start, which closes it.
};

/// An outline of lines and curves, in DIPs, to fill or stroke with a Painter (SPEC-0054). Plain
/// data: copyable, movable, comparable. Every method returns the path, so calls chain.
class Path {
public:
    Path& moveTo(Point to);
    /// Starts a sub-path at (0, 0) first if none is open; likewise quadTo and cubicTo.
    Path& lineTo(Point to);
    Path& quadTo(Point control, Point to);
    Path& cubicTo(Point control1, Point control2, Point to);
    /// A circular arc around `center` from `startAngle`, sweeping `sweepAngle` (radians; positive
    /// sweeps turn clockwise on screen, since y grows downwards). It is joined to the current point
    /// by a line, or starts a sub-path. Ignored if the radius is not finite and positive.
    Path& arc(Point center, float radius, float startAngle, float sweepAngle);
    /// Closes the open sub-path; ignored when none is open.
    Path& close();

    /// A closed rectangle, clockwise from its top-left corner.
    Path& addRect(Rect rect);
    /// A closed rectangle with rounded corners; radii are limited to half the smaller side.
    Path& addRoundedRect(Rect rect, CornerRadii radii);
    /// A closed ellipse inside `bounds`.
    Path& addEllipse(Rect bounds);
    Path& addCircle(Point center, float radius);
    /// Lines through `points`; closed if asked. Nothing for an empty span.
    Path& addPolygon(std::span<const Point> points, bool closed);

    [[nodiscard]] bool empty() const noexcept { return m_verbs.empty(); }

    /// Whether every point is finite.
    [[nodiscard]] bool isFinite() const noexcept;

    [[nodiscard]] std::span<const PathVerb> verbs() const noexcept { return m_verbs; }

    [[nodiscard]] std::span<const Point> points() const noexcept { return m_points; }

    friend bool operator==(const Path&, const Path&) = default;

private:
    void ensureOpen();

    std::vector<PathVerb> m_verbs;
    std::vector<Point> m_points;
    bool m_open = false; ///< A sub-path is open.
    Point m_start;       ///< The open sub-path's first point.
};

} // namespace coil::render
