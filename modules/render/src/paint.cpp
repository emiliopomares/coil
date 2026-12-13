#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/paint.hpp>

#include <algorithm>
#include <cmath>
#include <expected>
#include <iterator>
#include <numbers>
#include <utility>
#include <variant>
#include <vector>

namespace coil::render {

namespace {

bool isFinite(Point point) {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

bool isFinite(Color color) {
    return std::isfinite(color.r) && std::isfinite(color.g) && std::isfinite(color.b) &&
           std::isfinite(color.a);
}

/// At least two stops; offsets finite, in [0, 1] and non-decreasing; colours finite.
bool areValid(const std::vector<GradientStop>& stops) {
    if (stops.size() < 2) {
        return false;
    }
    float previous = 0.0F;
    for (const GradientStop& stop : stops) {
        if (std::isnan(stop.offset) || stop.offset < previous || stop.offset > 1.0F ||
            !isFinite(stop.color)) {
            return false;
        }
        previous = stop.offset;
    }
    return true;
}

std::unexpected<Error> invalidGradient() {
    return makeUnexpected(ErrorCode::InvalidArgument,
                          "a gradient needs >= 2 ordered stops in [0, 1] and finite geometry");
}

} // namespace

Expected<Paint> linearGradient(Point start, Point end, std::vector<GradientStop> stops) {
    if (!areValid(stops) || !isFinite(start) || !isFinite(end)) {
        return invalidGradient();
    }
    return Paint{LinearGradient{.start = start, .end = end, .stops = std::move(stops)}};
}

Expected<Paint> radialGradient(Point center, float radius, std::vector<GradientStop> stops) {
    if (!areValid(stops) || !isFinite(center) || !std::isfinite(radius) || radius <= 0.0F) {
        return invalidGradient();
    }
    return Paint{RadialGradient{.center = center, .radius = radius, .stops = std::move(stops)}};
}

Expected<Paint> sweepGradient(Point center, float startAngle, std::vector<GradientStop> stops) {
    if (!areValid(stops) || !isFinite(center) || !std::isfinite(startAngle)) {
        return invalidGradient();
    }
    return Paint{
        SweepGradient{.center = center, .startAngle = startAngle, .stops = std::move(stops)}};
}

namespace {

/// Premultiplied components.
struct Premultiplied {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float a = 0.0F;
};

Premultiplied premultiply(Color color) {
    return Premultiplied{
        .r = color.r * color.a, .g = color.g * color.a, .b = color.b * color.a, .a = color.a};
}

Color straight(Premultiplied color) {
    if (color.a <= 0.0F) {
        return Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
    }
    return Color{
        .r = color.r / color.a, .g = color.g / color.a, .b = color.b / color.a, .a = color.a};
}

/// The stops' colour at `t` (rule 7).
Color colorAt(const std::vector<GradientStop>& stops, float t) {
    if (stops.empty()) {
        return Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
    }
    const float at = std::isnan(t) ? 0.0F : std::clamp(t, 0.0F, 1.0F);
    const auto after =
        std::ranges::find_if(stops, [at](const GradientStop& stop) { return stop.offset > at; });
    if (after == stops.begin()) {
        return stops.front().color;
    }
    if (after == stops.end()) {
        return stops.back().color;
    }
    const GradientStop& low = *std::prev(after);
    const GradientStop& high = *after;
    const float f = (at - low.offset) / (high.offset - low.offset);
    const Premultiplied a = premultiply(low.color);
    const Premultiplied b = premultiply(high.color);
    return straight(Premultiplied{.r = a.r + ((b.r - a.r) * f),
                                  .g = a.g + ((b.g - a.g) * f),
                                  .b = a.b + ((b.b - a.b) * f),
                                  .a = a.a + ((b.a - a.a) * f)});
}

} // namespace

Color paintAt(const Paint& paint, Point point) {
    struct Visitor {
        Point p;

        Color operator()(const Color& color) const { return color; }

        Color operator()(const LinearGradient& g) const {
            const float dx = g.end.x - g.start.x;
            const float dy = g.end.y - g.start.y;
            const float squared = (dx * dx) + (dy * dy);
            const float t = squared > 0.0F
                                ? (((p.x - g.start.x) * dx) + ((p.y - g.start.y) * dy)) / squared
                                : 0.0F;
            return colorAt(g.stops, t);
        }

        Color operator()(const RadialGradient& g) const {
            const float distance = std::hypot(p.x - g.center.x, p.y - g.center.y);
            return colorAt(g.stops, g.radius > 0.0F ? distance / g.radius : 1.0F);
        }

        Color operator()(const SweepGradient& g) const {
            constexpr float kTurn = 2.0F * std::numbers::pi_v<float>;
            float angle =
                std::fmod(std::atan2(p.y - g.center.y, p.x - g.center.x) - g.startAngle, kTurn);
            if (angle < 0.0F) {
                angle += kTurn;
            }
            return colorAt(g.stops, angle / kTurn);
        }
    };

    return std::visit(Visitor{.p = point}, paint);
}

} // namespace coil::render
