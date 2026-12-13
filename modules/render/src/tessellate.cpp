#include <coil/foundation/geometry.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/path.hpp>
#include <coil/render/tessellate.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace coil::render {

namespace {

constexpr float kMinTolerance = 0.001F;
/// Points closer than this are one point.
constexpr float kSamePoint = 1e-5F;
/// Most line segments one curve becomes.
constexpr float kMaxPieces = 1000.0F;
/// Most segments one round join, cap or dot becomes.
constexpr float kMaxArcSteps = 64.0F;
/// How far beside an edge a fill samples which side is inside, in DIPs.
constexpr float kSideProbe = 1e-3F;

Point operator+(Point a, Point b) {
    return Point{.x = a.x + b.x, .y = a.y + b.y};
}

Point operator-(Point a, Point b) {
    return Point{.x = a.x - b.x, .y = a.y - b.y};
}

Point operator-(Point a) {
    return Point{.x = -a.x, .y = -a.y};
}

Point operator*(Point a, float k) {
    return Point{.x = a.x * k, .y = a.y * k};
}

float dot(Point a, Point b) {
    return (a.x * b.x) + (a.y * b.y);
}

float cross(Point a, Point b) {
    return (a.x * b.y) - (a.y * b.x);
}

float length(Point a) {
    return std::hypot(a.x, a.y);
}

/// The unit vector along `a`; (1, 0) for a zero vector.
Point unit(Point a) {
    const float size = length(a);
    return size > 0.0F ? a * (1.0F / size) : Point{.x = 1.0F, .y = 0.0F};
}

/// `a` turned a quarter turn: the left side of a direction, on a y-down screen the side
/// counter-clockwise from it.
Point perpendicular(Point a) {
    return Point{.x = -a.y, .y = a.x};
}

Point rotate(Point a, float angle) {
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return Point{.x = (a.x * c) - (a.y * s), .y = (a.x * s) + (a.y * c)};
}

/// A flattened sub-path.
struct Polyline {
    std::vector<Point> points;
    bool closed = false;
};

/// Pieces a curve needs to stay within `tolerance` of its chords (Wang's formula): `deviation` is
/// the largest second difference of its control points, `factor` d(d-1)/8 for degree d.
int pieces(float deviation, float factor, float tolerance) {
    const float count = std::ceil(std::sqrt(factor * deviation / tolerance));
    return static_cast<int>(std::clamp(count, 1.0F, kMaxPieces));
}

void append(std::vector<Point>& points, Point point) {
    if (points.empty() || length(point - points.back()) > kSamePoint) {
        points.push_back(point);
    }
}

/// `path` as polylines (rule 1): no repeated points, and a closed polyline does not repeat its
/// first point at the end.
std::vector<Polyline> flatten(const Path& path, float tolerance) {
    std::vector<Polyline> lines;
    auto next = path.points().begin();
    const auto take = [&next] { return *next++; };
    for (const PathVerb verb : path.verbs()) {
        if (verb == PathVerb::Move) {
            lines.push_back(Polyline{.points = {take()}, .closed = false});
            continue;
        }
        Polyline& line = lines.back(); // Path opens a sub-path before any other verb
        const Point from = line.points.back();
        switch (verb) {
        case PathVerb::Line:
            append(line.points, take());
            break;
        case PathVerb::Quad: {
            const Point control = take();
            const Point to = take();
            const int count = pieces(length(from - (control * 2.0F) + to), 2.0F / 8.0F, tolerance);
            for (int piece = 1; piece <= count; ++piece) {
                const float t = static_cast<float>(piece) / static_cast<float>(count);
                const float u = 1.0F - t;
                append(line.points, (from * (u * u)) + (control * (2.0F * u * t)) + (to * (t * t)));
            }
            break;
        }
        case PathVerb::Cubic: {
            const Point c1 = take();
            const Point c2 = take();
            const Point to = take();
            const float deviation =
                std::max(length(from - (c1 * 2.0F) + c2), length(c1 - (c2 * 2.0F) + to));
            const int count = pieces(deviation, 6.0F / 8.0F, tolerance);
            for (int piece = 1; piece <= count; ++piece) {
                const float t = static_cast<float>(piece) / static_cast<float>(count);
                const float u = 1.0F - t;
                append(line.points, (from * (u * u * u)) + (c1 * (3.0F * u * u * t)) +
                                        (c2 * (3.0F * u * t * t)) + (to * (t * t * t)));
            }
            break;
        }
        case PathVerb::Close:
            line.closed = true;
            break;
        case PathVerb::Move:
            break;
        }
    }
    for (Polyline& line : lines) {
        if (line.closed && line.points.size() > 1 &&
            length(line.points.back() - line.points.front()) <= kSamePoint) {
            line.points.pop_back();
        }
    }
    return lines;
}

/// Builds a mesh's vertices and triangles.
class MeshBuilder {
public:
    std::uint32_t vertex(Point position, Point core, Point fringe, float coverage) {
        m_mesh.vertices.push_back(MeshVertex{.position = position,
                                             .coreOffset = core,
                                             .fringeOffset = fringe,
                                             .coverage = coverage});
        return static_cast<std::uint32_t>(m_mesh.vertices.size() - 1);
    }

    void triangle(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        m_mesh.indices.insert(m_mesh.indices.end(), {a, b, c});
    }

    void quad(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
        triangle(a, b, c);
        triangle(a, c, d);
    }

    [[nodiscard]] Mesh take(float halfWidth) {
        m_mesh.halfWidth = halfWidth;
        return std::move(m_mesh);
    }

private:
    Mesh m_mesh;
};

// ---- Fill ---------------------------------------------------------------------------------

/// A non-horizontal edge of a filled outline, top end first.
struct Edge {
    Point top;
    Point bottom;
    int winding = 0; ///< +1 when the outline runs downwards, -1 upwards.

    /// x where the edge crosses `y`, exact at both ends.
    [[nodiscard]] float xAt(float y) const {
        if (y <= top.y) {
            return top.x;
        }
        if (y >= bottom.y) {
            return bottom.x;
        }
        return top.x + ((y - top.y) * (bottom.x - top.x) / (bottom.y - top.y));
    }
};

std::vector<Edge> edgesOf(const std::vector<Polyline>& lines) {
    std::vector<Edge> edges;
    for (const Polyline& line : lines) {
        const std::size_t count = line.points.size();
        for (std::size_t i = 0; count > 1 && i < count; ++i) {
            const Point a = line.points.at(i);
            const Point b = line.points.at((i + 1) % count);
            if (a.y < b.y) {
                edges.push_back(Edge{.top = a, .bottom = b, .winding = 1});
            } else if (b.y < a.y) {
                edges.push_back(Edge{.top = b, .bottom = a, .winding = -1});
            }
        }
    }
    std::ranges::sort(edges, {}, [](const Edge& edge) { return edge.top.y; });
    return edges;
}

bool isInside(int winding, FillRule rule) {
    return rule == FillRule::NonZero ? winding != 0 : (winding % 2) != 0;
}

/// The y of the point where `a` and `b` cross strictly inside both, if they do.
std::optional<float> crossingY(const Edge& a, const Edge& b) {
    const Point r = a.bottom - a.top;
    const Point s = b.bottom - b.top;
    const float denominator = cross(r, s);
    if (denominator == 0.0F) {
        return std::nullopt;
    }
    const Point offset = b.top - a.top;
    const float t = cross(offset, s) / denominator;
    const float u = cross(offset, r) / denominator;
    if (t <= 0.0F || t >= 1.0F || u <= 0.0F || u >= 1.0F) {
        return std::nullopt;
    }
    return a.top.y + (t * r.y);
}

/// Every y where the set of edges, or their order, can change: ends and crossings.
std::vector<float> breakpoints(const std::vector<Edge>& edges) {
    std::vector<float> ys;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        ys.push_back(edges.at(i).top.y);
        ys.push_back(edges.at(i).bottom.y);
        // Sorted by top: later edges that start below this one's bottom cannot cross it.
        for (std::size_t j = i + 1; j < edges.size() && edges.at(j).top.y < edges.at(i).bottom.y;
             ++j) {
            if (const std::optional<float> y = crossingY(edges.at(i), edges.at(j))) {
                ys.push_back(*y);
            }
        }
    }
    std::ranges::sort(ys);
    const auto [first, last] = std::ranges::unique(ys);
    ys.erase(first, last);
    return ys;
}

/// The inside of the edges, as one trapezoid per span of each band between breakpoints.
void fillInterior(const std::vector<Edge>& edges, FillRule rule, MeshBuilder& out) {
    const std::vector<float> ys = breakpoints(edges);
    std::vector<const Edge*> active;
    std::size_t next = 0;

    struct Crossing {
        const Edge* edge;
        float x0;
        float x1;
    };

    std::vector<Crossing> crossings;
    for (std::size_t band = 0; band + 1 < ys.size(); ++band) {
        const float y0 = ys.at(band);
        const float y1 = ys.at(band + 1);
        std::erase_if(active, [y0](const Edge* edge) { return edge->bottom.y <= y0; });
        for (; next < edges.size() && edges.at(next).top.y <= y0; ++next) {
            active.push_back(&edges.at(next));
        }
        crossings.clear();
        for (const Edge* edge : active) {
            if (edge->top.y <= y0 && edge->bottom.y >= y1) {
                crossings.push_back(
                    Crossing{.edge = edge, .x0 = edge->xAt(y0), .x1 = edge->xAt(y1)});
            }
        }
        std::ranges::sort(crossings, {},
                          [](const Crossing& crossing) { return crossing.x0 + crossing.x1; });
        int winding = 0;
        const Crossing* left = nullptr;
        for (const Crossing& crossing : crossings) {
            const bool before = isInside(winding, rule);
            winding += crossing.edge->winding;
            const bool after = isInside(winding, rule);
            if (!before && after) {
                left = &crossing;
            } else if (before && !after && left != nullptr) {
                if (crossing.x0 - left->x0 <= kSamePoint && crossing.x1 - left->x1 <= kSamePoint) {
                    continue; // no width: coinciding edges
                }
                const Point none{};
                out.quad(out.vertex(Point{.x = left->x0, .y = y0}, none, none, 1.0F),
                         out.vertex(Point{.x = crossing.x0, .y = y0}, none, none, 1.0F),
                         out.vertex(Point{.x = crossing.x1, .y = y1}, none, none, 1.0F),
                         out.vertex(Point{.x = left->x1, .y = y1}, none, none, 1.0F));
            }
        }
    }
}

/// The winding number of the outlines around `point` (a ray towards +x). `edges` are sorted by
/// their tops, so the scan stops at the first edge starting below the point.
int windingAt(const std::vector<Edge>& edges, Point point) {
    int winding = 0;
    for (const Edge& edge : edges) {
        if (edge.top.y > point.y) {
            break;
        }
        if (point.y < edge.bottom.y && edge.xAt(point.y) > point.x) {
            winding += edge.winding;
        }
    }
    return winding;
}

/// The outward normal of edge a -> b: towards the side that is outside, if exactly one side is.
std::optional<Point> outwardNormal(const std::vector<Edge>& edges, FillRule rule, Point a,
                                   Point b) {
    const Point left = perpendicular(unit(b - a));
    const Point middle = (a + b) * 0.5F;
    const bool leftInside = isInside(windingAt(edges, middle + (left * kSideProbe)), rule);
    const bool rightInside = isInside(windingAt(edges, middle - (left * kSideProbe)), rule);
    if (leftInside == rightInside) {
        return std::nullopt;
    }
    return leftInside ? -left : left;
}

/// A one-pixel fringe outside every edge with an outside, and a wedge closing the gap at each
/// convex corner between two such edges (rule 6).
void fillFringe(const std::vector<Polyline>& lines, const std::vector<Edge>& edges, FillRule rule,
                MeshBuilder& out) {
    const Point none{};
    for (const Polyline& line : lines) {
        const std::size_t count = line.points.size();
        if (count < 3) {
            continue;
        }
        std::vector<std::optional<Point>> normals(count);
        for (std::size_t i = 0; i < count; ++i) {
            normals.at(i) =
                outwardNormal(edges, rule, line.points.at(i), line.points.at((i + 1) % count));
        }
        for (std::size_t i = 0; i < count; ++i) {
            const Point a = line.points.at(i);
            const Point b = line.points.at((i + 1) % count);
            if (const std::optional<Point>& normal = normals.at(i)) {
                out.quad(out.vertex(a, none, none, 1.0F), out.vertex(b, none, none, 1.0F),
                         out.vertex(b, none, *normal, 0.0F), out.vertex(a, none, *normal, 0.0F));
            }
            // The corner at b, between edge i and edge i + 1.
            const std::optional<Point>& after = normals.at((i + 1) % count);
            const Point direction = line.points.at((i + 2) % count) - b;
            const std::optional<Point>& before = normals.at(i);
            if (before && after && dot(direction, *before) < 0.0F) {
                out.triangle(out.vertex(b, none, none, 1.0F), out.vertex(b, none, *before, 0.0F),
                             out.vertex(b, none, *after, 0.0F));
            }
        }
    }
}

// ---- Stroke -------------------------------------------------------------------------------

/// The style's dash pattern made usable (rule 3): negative or non-finite lengths become 0, an odd
/// count is repeated once; empty when the pattern does not sum to a positive length.
std::vector<float> dashPattern(const StrokeStyle& style) {
    std::vector<float> pattern;
    pattern.reserve(2 * style.dashes.size());
    for (const float dash : style.dashes) {
        pattern.push_back(std::isfinite(dash) ? std::max(dash, 0.0F) : 0.0F);
    }
    if (pattern.size() % 2 == 1) {
        const std::vector<float> once = pattern;
        pattern.insert(pattern.end(), once.begin(), once.end());
    }
    float total = 0.0F;
    for (const float dash : pattern) {
        total += dash;
    }
    return total > 0.0F ? pattern : std::vector<float>{};
}

/// Walks a dash pattern along a line, cutting it into the pieces that are on.
class DashWalker {
public:
    /// Starts `offset` DIPs into `pattern` (non-empty, with a positive sum).
    DashWalker(const std::vector<float>& pattern, float offset)
        : m_pattern(&pattern) {
        float total = 0.0F;
        for (const float dash : pattern) {
            total += dash;
        }
        float into = std::fmod(std::isfinite(offset) ? offset : 0.0F, total);
        if (into < 0.0F) {
            into += total;
        }
        while (into >= pattern.at(m_dash)) {
            into -= pattern.at(m_dash);
            m_dash = (m_dash + 1) % pattern.size();
        }
        m_left = pattern.at(m_dash) - into;
        m_on = m_dash % 2 == 0;
    }

    /// Adds the on pieces of the polyline through `points` to `pieces`.
    void walk(const std::vector<Point>& points, std::vector<Polyline>& pieces) {
        if (m_on && !points.empty()) {
            m_current.points.push_back(points.front());
        }
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            segment(points.at(i), points.at(i + 1), pieces);
        }
        if (m_on && !m_current.points.empty()) {
            pieces.push_back(std::move(m_current));
        }
    }

private:
    void segment(Point from, Point to, std::vector<Polyline>& pieces) {
        float rest = length(to - from);
        while (rest > m_left) {
            const Point cut = from + ((to - from) * (m_left / rest));
            if (m_on) {
                append(m_current.points, cut);
                pieces.push_back(std::move(m_current));
                m_current = Polyline{};
            } else {
                m_current.points.push_back(cut);
            }
            rest -= m_left;
            from = cut;
            m_dash = (m_dash + 1) % m_pattern->size();
            m_on = !m_on;
            m_left = m_pattern->at(m_dash);
        }
        m_left -= rest;
        if (m_on) {
            append(m_current.points, to);
        }
    }

    const std::vector<float>* m_pattern;
    std::size_t m_dash = 0;
    float m_left = 0.0F; ///< Of the current dash or gap.
    bool m_on = true;
    Polyline m_current;
};

/// The dash pieces of `lines` (rule 3); `lines` unchanged without a usable pattern.
std::vector<Polyline> dashed(std::vector<Polyline> lines, const StrokeStyle& style) {
    const std::vector<float> pattern = dashPattern(style);
    if (pattern.empty()) {
        return lines;
    }
    std::vector<Polyline> pieces;
    for (const Polyline& line : lines) {
        std::vector<Point> points = line.points;
        if (line.closed && points.size() > 1) {
            points.push_back(points.front());
        }
        DashWalker{pattern, style.dashOffset}.walk(points, pieces);
    }
    return pieces;
}

/// One corner of a fan around a point: its core offset and its fringe offset.
struct Spoke {
    Point core;
    Point fringe;
};

/// A fan of core triangles around `center` through `spokes`, and a fringe quad outside each pair
/// of neighbouring spokes (back to the first when `loop`).
void fan(MeshBuilder& out, Point center, const std::vector<Spoke>& spokes, bool loop) {
    const Point none{};
    const std::uint32_t middle = out.vertex(center, none, none, 1.0F);
    const std::size_t count = spokes.size();
    const std::size_t pairs = loop ? count : count - 1;
    for (std::size_t i = 0; count > 1 && i < pairs; ++i) {
        const Spoke& a = spokes.at(i);
        const Spoke& b = spokes.at((i + 1) % count);
        const std::uint32_t innerA = out.vertex(center, a.core, none, 1.0F);
        const std::uint32_t innerB = out.vertex(center, b.core, none, 1.0F);
        out.triangle(middle, innerA, innerB);
        out.quad(innerA, innerB, out.vertex(center, b.core, b.fringe, 0.0F),
                 out.vertex(center, a.core, a.fringe, 0.0F));
    }
}

/// Steps for a round piece turning `angle` radians at radius `halfWidth`, within `tolerance`.
int arcSteps(float angle, float halfWidth, float tolerance) {
    const float ratio =
        std::clamp(1.0F - (tolerance / std::max(halfWidth, tolerance)), -1.0F, 1.0F);
    const float step = std::max(2.0F * std::acos(ratio), 0.01F);
    return static_cast<int>(std::clamp(std::ceil(std::abs(angle) / step), 1.0F, kMaxArcSteps));
}

/// Spokes along an arc from `from`, turning `angle` radians, as their own fringe.
std::vector<Spoke> arcSpokes(Point from, float angle, int steps) {
    std::vector<Spoke> spokes;
    for (int step = 0; step <= steps; ++step) {
        const Point direction =
            rotate(from, angle * static_cast<float>(step) / static_cast<float>(steps));
        spokes.push_back(Spoke{.core = direction, .fringe = direction});
    }
    return spokes;
}

class Stroker {
public:
    Stroker(const StrokeStyle& style, float tolerance)
        : m_style(&style)
        , m_halfWidth(style.width / 2.0F)
        , m_tolerance(tolerance) {}

    void stroke(const Polyline& line) {
        const std::size_t count = line.points.size();
        if (count == 1) {
            dot(line.points.front());
            return;
        }
        // Two points closed are one segment there and back: stroke it open.
        const bool closed = line.closed && count > 2;
        const std::size_t segments = closed ? count : count - 1;
        for (std::size_t i = 0; i < segments; ++i) {
            body(line.points.at(i), line.points.at((i + 1) % count));
        }
        const std::size_t joins = closed ? count : count - 2;
        for (std::size_t j = 0; j < joins; ++j) {
            const std::size_t at = closed ? j : j + 1;
            join(line.points.at((at + count - 1) % count), line.points.at(at),
                 line.points.at((at + 1) % count));
        }
        if (!closed) {
            cap(line.points.at(0), unit(line.points.at(1) - line.points.at(0)));
            cap(line.points.at(count - 1),
                unit(line.points.at(count - 2) - line.points.at(count - 1)));
        }
    }

    [[nodiscard]] Mesh take() { return m_out.take(m_halfWidth); }

private:
    /// A segment's core and its fringe on both sides.
    void body(Point from, Point to) {
        const Point n = perpendicular(unit(to - from));
        const Point none{};
        const std::uint32_t leftFrom = m_out.vertex(from, n, none, 1.0F);
        const std::uint32_t leftTo = m_out.vertex(to, n, none, 1.0F);
        const std::uint32_t rightFrom = m_out.vertex(from, -n, none, 1.0F);
        const std::uint32_t rightTo = m_out.vertex(to, -n, none, 1.0F);
        m_out.quad(leftFrom, leftTo, rightTo, rightFrom);
        m_out.quad(m_out.vertex(from, n, n, 0.0F), m_out.vertex(to, n, n, 0.0F), leftTo, leftFrom);
        m_out.quad(rightFrom, rightTo, m_out.vertex(to, -n, -n, 0.0F),
                   m_out.vertex(from, -n, -n, 0.0F));
    }

    /// The outside of the turn at `at`, between the segments from `before` and to `after`.
    void join(Point before, Point at, Point after) {
        const Point d0 = unit(at - before);
        const Point d1 = unit(after - at);
        const float turn = cross(d0, d1);
        if (std::abs(turn) < 1e-6F && render::dot(d0, d1) > 0.0F) {
            return; // straight on: the bodies meet exactly
        }
        // y grows downwards: a positive cross product turns towards the left normal's side, so
        // the outside of the turn is the right side.
        const float side = turn > 0.0F ? -1.0F : 1.0F;
        const Point outer0 = perpendicular(d0) * side;
        const Point outer1 = perpendicular(d1) * side;
        const float cosine = std::clamp(render::dot(outer0, outer1), -1.0F, 1.0F);
        const LineJoin kind = m_style->join;
        if (kind == LineJoin::Round) {
            const float angle = std::acos(cosine) * (cross(outer0, outer1) >= 0.0F ? 1.0F : -1.0F);
            fan(m_out, at, arcSpokes(outer0, angle, arcSteps(angle, m_halfWidth, m_tolerance)),
                false);
            return;
        }
        if (kind == LineJoin::Miter && cosine > -0.9999F) {
            const Point miter = (outer0 + outer1) * (1.0F / (1.0F + cosine));
            if (length(miter) <= m_style->miterLimit) {
                const std::vector<Spoke> spokes{Spoke{.core = outer0, .fringe = outer0},
                                                Spoke{.core = miter, .fringe = miter},
                                                Spoke{.core = outer1, .fringe = outer1}};
                fan(m_out, at, spokes, false);
                return;
            }
        }
        const std::vector<Spoke> bevel{Spoke{.core = outer0, .fringe = outer0},
                                       Spoke{.core = outer1, .fringe = outer1}};
        fan(m_out, at, bevel, false);
    }

    /// The end at `at` of a line leaving in `direction` (into the line).
    void cap(Point at, Point direction) {
        const Point n = perpendicular(direction);
        const Point back = -direction;
        switch (m_style->cap) {
        case LineCap::Butt: {
            const std::vector<Spoke> spokes{
                Spoke{.core = n, .fringe = n}, Spoke{.core = n, .fringe = n + back},
                Spoke{.core = -n, .fringe = -n + back}, Spoke{.core = -n, .fringe = -n}};
            fan(m_out, at, spokes, false);
            break;
        }
        case LineCap::Square: {
            const std::vector<Spoke> spokes{
                Spoke{.core = n, .fringe = n}, Spoke{.core = n + back, .fringe = n + back},
                Spoke{.core = -n + back, .fringe = -n + back}, Spoke{.core = -n, .fringe = -n}};
            fan(m_out, at, spokes, false);
            break;
        }
        case LineCap::Round: {
            // From the left side round the back to the right side.
            constexpr float kHalfTurn = std::numbers::pi_v<float>;
            const float angle = cross(n, back) >= 0.0F ? kHalfTurn : -kHalfTurn;
            fan(m_out, at, arcSpokes(n, angle, arcSteps(angle, m_halfWidth, m_tolerance)), false);
            break;
        }
        }
    }

    /// A sub-path of one point: a disc for round caps, a square for square caps, else nothing.
    void dot(Point at) {
        constexpr float kFullTurn = 2.0F * std::numbers::pi_v<float>;
        const Point right{.x = 1.0F, .y = 0.0F};
        if (m_style->cap == LineCap::Round) {
            std::vector<Spoke> spokes =
                arcSpokes(right, kFullTurn, arcSteps(kFullTurn, m_halfWidth, m_tolerance));
            spokes.pop_back(); // the loop closes it
            fan(m_out, at, spokes, true);
        } else if (m_style->cap == LineCap::Square) {
            std::vector<Spoke> spokes;
            for (const Point corner :
                 {Point{.x = 1.0F, .y = 1.0F}, Point{.x = -1.0F, .y = 1.0F},
                  Point{.x = -1.0F, .y = -1.0F}, Point{.x = 1.0F, .y = -1.0F}}) {
                spokes.push_back(Spoke{.core = corner, .fringe = corner});
            }
            fan(m_out, at, spokes, true);
        }
    }

    const StrokeStyle* m_style;
    float m_halfWidth;
    float m_tolerance;
    MeshBuilder m_out;
};

} // namespace

Point vertexPixel(const Mesh& mesh, const MeshVertex& vertex, float scale) noexcept {
    const float core =
        mesh.halfWidth > 0.0F ? std::max((mesh.halfWidth * scale) - 0.5F, 0.0F) : 0.0F;
    return Point{
        .x = (vertex.position.x * scale) + (vertex.coreOffset.x * core) + vertex.fringeOffset.x,
        .y = (vertex.position.y * scale) + (vertex.coreOffset.y * core) + vertex.fringeOffset.y};
}

float vertexCoverage(const Mesh& mesh, const MeshVertex& vertex, float scale) noexcept {
    if (mesh.halfWidth > 0.0F) {
        return vertex.coverage * std::min(1.0F, 2.0F * mesh.halfWidth * scale);
    }
    return vertex.coverage;
}

Mesh tessellateFill(const Path& path, FillRule rule, float tolerance) {
    const std::vector<Polyline> lines = flatten(path, std::max(tolerance, kMinTolerance));
    const std::vector<Edge> edges = edgesOf(lines);
    MeshBuilder out;
    fillInterior(edges, rule, out);
    fillFringe(lines, edges, rule, out);
    return out.take(0.0F);
}

Mesh tessellateStroke(const Path& path, const StrokeStyle& style, float tolerance) {
    if (!std::isfinite(style.width) || style.width <= 0.0F) {
        return Mesh{};
    }
    const float limit = std::max(tolerance, kMinTolerance);
    Stroker stroker{style, limit};
    for (const Polyline& line : dashed(flatten(path, limit), style)) {
        if (!line.points.empty()) {
            stroker.stroke(line);
        }
    }
    return stroker.take();
}

} // namespace coil::render
