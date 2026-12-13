#include <coil/foundation/geometry.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/path.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>

namespace coil::render {

namespace {

/// Each cubic of an arc sweeps at most a quarter turn, which keeps it within 0.03% of the circle.
constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0F;

/// Control-point distance for a cubic approximating a circular arc of `sweep` radians, per unit
/// radius.
float arcHandle(float sweep) {
    return 4.0F / 3.0F * std::tan(sweep / 4.0F);
}

Point onCircle(Point center, float radius, float angle) {
    return Point{.x = center.x + (radius * std::cos(angle)),
                 .y = center.y + (radius * std::sin(angle))};
}

bool finitePoint(Point point) {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

/// NaN or negative -> 0; then at most `limit`.
float limitRadius(float radius, float limit) {
    return (std::isnan(radius) || radius < 0.0F) ? 0.0F : std::min(radius, limit);
}

} // namespace

Path& Path::moveTo(Point to) {
    m_verbs.push_back(PathVerb::Move);
    m_points.push_back(to);
    m_open = true;
    m_start = to;
    return *this;
}

Path& Path::lineTo(Point to) {
    ensureOpen();
    m_verbs.push_back(PathVerb::Line);
    m_points.push_back(to);
    return *this;
}

Path& Path::quadTo(Point control, Point to) {
    ensureOpen();
    m_verbs.push_back(PathVerb::Quad);
    m_points.push_back(control);
    m_points.push_back(to);
    return *this;
}

Path& Path::cubicTo(Point control1, Point control2, Point to) {
    ensureOpen();
    m_verbs.push_back(PathVerb::Cubic);
    m_points.push_back(control1);
    m_points.push_back(control2);
    m_points.push_back(to);
    return *this;
}

Path& Path::arc(Point center, float radius, float startAngle, float sweepAngle) {
    if (!std::isfinite(radius) || radius <= 0.0F || !std::isfinite(startAngle) ||
        !std::isfinite(sweepAngle) || !finitePoint(center)) {
        return *this;
    }
    const Point start = onCircle(center, radius, startAngle);
    if (m_open) {
        lineTo(start);
    } else {
        moveTo(start);
    }
    const auto pieces =
        static_cast<int>(std::max(1.0F, std::ceil(std::abs(sweepAngle) / kQuarterTurn)));
    const float step = sweepAngle / static_cast<float>(pieces);
    const float handle = arcHandle(step) * radius;
    float angle = startAngle;
    for (int piece = 0; piece < pieces; ++piece) {
        const float next = angle + step;
        const Point from = onCircle(center, radius, angle);
        const Point to = onCircle(center, radius, next);
        // Tangents at both ends, pointing along the sweep.
        const Point control1{.x = from.x - (handle * std::sin(angle)),
                             .y = from.y + (handle * std::cos(angle))};
        const Point control2{.x = to.x + (handle * std::sin(next)),
                             .y = to.y - (handle * std::cos(next))};
        cubicTo(control1, control2, to);
        angle = next;
    }
    return *this;
}

Path& Path::close() {
    if (m_open) {
        m_verbs.push_back(PathVerb::Close);
        m_open = false;
    }
    return *this;
}

Path& Path::addRect(Rect rect) {
    moveTo(Point{.x = rect.left(), .y = rect.top()});
    lineTo(Point{.x = rect.right(), .y = rect.top()});
    lineTo(Point{.x = rect.right(), .y = rect.bottom()});
    lineTo(Point{.x = rect.left(), .y = rect.bottom()});
    return close();
}

Path& Path::addRoundedRect(Rect rect, CornerRadii radii) {
    const float limit = std::max(0.0F, std::min(rect.size.width, rect.size.height) / 2.0F);
    const float topLeft = limitRadius(radii.topLeft, limit);
    const float topRight = limitRadius(radii.topRight, limit);
    const float bottomRight = limitRadius(radii.bottomRight, limit);
    const float bottomLeft = limitRadius(radii.bottomLeft, limit);
    constexpr float kPi = std::numbers::pi_v<float>;
    moveTo(Point{.x = rect.left() + topLeft, .y = rect.top()});
    lineTo(Point{.x = rect.right() - topRight, .y = rect.top()});
    if (topRight > 0.0F) {
        arc(Point{.x = rect.right() - topRight, .y = rect.top() + topRight}, topRight, -kPi / 2.0F,
            kPi / 2.0F);
    }
    lineTo(Point{.x = rect.right(), .y = rect.bottom() - bottomRight});
    if (bottomRight > 0.0F) {
        arc(Point{.x = rect.right() - bottomRight, .y = rect.bottom() - bottomRight}, bottomRight,
            0.0F, kPi / 2.0F);
    }
    lineTo(Point{.x = rect.left() + bottomLeft, .y = rect.bottom()});
    if (bottomLeft > 0.0F) {
        arc(Point{.x = rect.left() + bottomLeft, .y = rect.bottom() - bottomLeft}, bottomLeft,
            kPi / 2.0F, kPi / 2.0F);
    }
    lineTo(Point{.x = rect.left(), .y = rect.top() + topLeft});
    if (topLeft > 0.0F) {
        arc(Point{.x = rect.left() + topLeft, .y = rect.top() + topLeft}, topLeft, kPi, kPi / 2.0F);
    }
    return close();
}

Path& Path::addEllipse(Rect bounds) {
    const float rx = bounds.size.width / 2.0F;
    const float ry = bounds.size.height / 2.0F;
    const Point c{.x = bounds.left() + rx, .y = bounds.top() + ry};
    const float hx = rx * arcHandle(kQuarterTurn);
    const float hy = ry * arcHandle(kQuarterTurn);
    moveTo(Point{.x = c.x + rx, .y = c.y});
    cubicTo(Point{.x = c.x + rx, .y = c.y + hy}, Point{.x = c.x + hx, .y = c.y + ry},
            Point{.x = c.x, .y = c.y + ry});
    cubicTo(Point{.x = c.x - hx, .y = c.y + ry}, Point{.x = c.x - rx, .y = c.y + hy},
            Point{.x = c.x - rx, .y = c.y});
    cubicTo(Point{.x = c.x - rx, .y = c.y - hy}, Point{.x = c.x - hx, .y = c.y - ry},
            Point{.x = c.x, .y = c.y - ry});
    cubicTo(Point{.x = c.x + hx, .y = c.y - ry}, Point{.x = c.x + rx, .y = c.y - hy},
            Point{.x = c.x + rx, .y = c.y});
    return close();
}

Path& Path::addCircle(Point center, float radius) {
    return addEllipse(Rect{.origin = Point{.x = center.x - radius, .y = center.y - radius},
                           .size = Size{.width = 2.0F * radius, .height = 2.0F * radius}});
}

Path& Path::addPolygon(std::span<const Point> points, bool closed) {
    if (points.empty()) {
        return *this;
    }
    moveTo(points.front());
    for (const Point point : points.subspan(1)) {
        lineTo(point);
    }
    return closed ? close() : *this;
}

bool Path::isFinite() const noexcept {
    return std::ranges::all_of(m_points, [](Point point) { return finitePoint(point); });
}

void Path::ensureOpen() {
    if (!m_open) {
        moveTo(m_verbs.empty() || m_verbs.back() != PathVerb::Close ? Point{} : m_start);
    }
}

} // namespace coil::render
