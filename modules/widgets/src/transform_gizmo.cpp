#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/widgets/transform_gizmo.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

using foundation::Point;
using foundation::Rect;

/// Below this many DIPs per world unit an axis is taken to point straight at the viewer.
constexpr float kEndOn = 0.05F;
/// How many segments a ring is drawn with.
constexpr std::size_t kRingSegments = 64;
/// The Scale handles' boxes, as a share of the head size.
constexpr float kBoxShare = 0.8F;
/// The middle of Move and Scale handles starts this far out, as a share of the length, so that
/// presses on the target itself still reach the view.
constexpr float kInnerGap = 0.18F;

constexpr std::array kAxes{GizmoAxis::X, GizmoAxis::Y, GizmoAxis::Z};

Vector3 unitOf(GizmoAxis axis) {
    switch (axis) {
    case GizmoAxis::X:
        return {.x = 1.0F};
    case GizmoAxis::Y:
        return {.y = 1.0F};
    case GizmoAxis::Z:
        return {.z = 1.0F};
    }
    return {};
}

Vector3 plus(Vector3 a, Vector3 b) {
    return {.x = a.x + b.x, .y = a.y + b.y, .z = a.z + b.z};
}

Vector3 times(Vector3 a, float by) {
    return {.x = a.x * by, .y = a.y * by, .z = a.z * by};
}

Point minus(Point a, Point b) {
    return {.x = a.x - b.x, .y = a.y - b.y};
}

Point along(Point from, Point direction, float by) {
    return {.x = from.x + (direction.x * by), .y = from.y + (direction.y * by)};
}

float lengthOf(Point vector) {
    return std::hypot(vector.x, vector.y);
}

float dot(Point a, Point b) {
    return (a.x * b.x) + (a.y * b.y);
}

/// The distance from `point` to the segment from `a` to `b`.
float distanceToSegment(Point point, Point a, Point b) {
    const Point ab = minus(b, a);
    const float squared = dot(ab, ab);
    const float share =
        squared > 0.0F ? std::clamp(dot(minus(point, a), ab) / squared, 0.0F, 1.0F) : 0.0F;
    return lengthOf(minus(point, along(a, ab, share)));
}

/// `amount` to the nearest multiple of `step`, unless `step` is 0.
float snapped(float amount, float step) {
    return step > 0.0F ? std::round(amount / step) * step : amount;
}

/// Whether `point` lies in `rect`, edges included.
bool inside(Rect rect, Point point) {
    return point.x >= rect.left() && point.x <= rect.right() && point.y >= rect.top() &&
           point.y <= rect.bottom();
}

/// A square of side `side` centred on `centre`.
Rect squareAround(Point centre, float side) {
    return {.origin = {.x = centre.x - (side / 2.0F), .y = centre.y - (side / 2.0F)},
            .size = {.width = side, .height = side}};
}

/// +1 if `ring` runs the way screen angles grow around `middle` (atan2 in y-down coordinates),
/// else -1.
float turnOf(const std::vector<Point>& ring, Point middle) {
    if (ring.size() < 2) {
        return 1.0F;
    }
    const Point first = minus(ring.at(0), middle);
    const Point second = minus(ring.at(1), middle);
    return ((first.x * second.y) - (first.y * second.x)) >= 0.0F ? 1.0F : -1.0F;
}

const char* segmentOf(std::optional<GizmoAxis> axis) {
    if (!axis) {
        return "all";
    }
    switch (*axis) {
    case GizmoAxis::X:
        return "x";
    case GizmoAxis::Y:
        return "y";
    case GizmoAxis::Z:
        return "z";
    }
    return "";
}

const char* verbOf(GizmoMode mode) {
    switch (mode) {
    case GizmoMode::Move:
        return "Move";
    case GizmoMode::Rotate:
        return "Rotate";
    case GizmoMode::Scale:
        return "Scale";
    }
    return "";
}

/// Whether `held` has the platform's command key.
bool commandHeld(platform::KeyModifiers held) {
    const platform::KeyModifiers command = platform::commandModifier();
    return (command.control && held.control) || (command.super && held.super);
}

} // namespace

TransformGizmo::TransformGizmo(core::UiContext& context, GizmoStyle style)
    : Widget(context)
    , m_style{style} {}

void TransformGizmo::setProjection(Projection projection) {
    m_projection = std::move(projection);
    invalidate();
}

void TransformGizmo::setTarget(std::optional<Vector3> target) {
    if (m_target == target) {
        return;
    }
    m_target = target;
    setFocusable(target.has_value()); // It takes the keyboard for Escape while dragging.
    invalidate();
}

void TransformGizmo::setMode(GizmoMode mode) {
    if (m_drag) {
        if (m_onChange) {
            m_onChange(GizmoEdit{.mode = m_mode,
                                 .axis = m_drag->axis,
                                 .amount = m_mode == GizmoMode::Scale ? 1.0F : 0.0F});
        }
        end(false);
    }
    m_mode = mode;
    m_hovered.reset();
    invalidate();
}

void TransformGizmo::setOnBegin(std::function<void(GizmoMode, std::optional<GizmoAxis>)> onBegin) {
    m_onBegin = std::move(onBegin);
}

void TransformGizmo::setOnChange(std::function<void(const GizmoEdit&)> onChange) {
    m_onChange = std::move(onChange);
}

void TransformGizmo::setOnEnd(std::function<void(bool)> onEnd) {
    m_onEnd = std::move(onEnd);
}

std::optional<Point> TransformGizmo::centre() const {
    if (!m_target || !m_projection) {
        return std::nullopt;
    }
    return m_projection(*m_target);
}

std::array<std::optional<Point>, 3> TransformGizmo::axisUnits(Point middle, Vector3 target) const {
    std::array<std::optional<Point>, 3> units{};
    for (std::size_t i = 0; i < kAxes.size(); ++i) {
        if (const std::optional<Point> tip = m_projection(plus(target, unitOf(kAxes.at(i))))) {
            units.at(i) = minus(*tip, middle);
        }
    }
    return units;
}

std::vector<Point> TransformGizmo::ringOf(std::size_t index, Vector3 target, float radius) const {
    // The ring turns from the next axis towards the one after (right-handed).
    const Vector3 from = unitOf(kAxes.at((index + 1) % kAxes.size()));
    const Vector3 towards = unitOf(kAxes.at((index + 2) % kAxes.size()));
    std::vector<Point> ring;
    ring.reserve(kRingSegments + 1);
    for (std::size_t step = 0; step <= kRingSegments; ++step) {
        const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(step) /
                            static_cast<float>(kRingSegments);
        const Vector3 offset =
            plus(times(from, std::cos(angle) * radius), times(towards, std::sin(angle) * radius));
        if (const std::optional<Point> point = m_projection(plus(target, offset))) {
            ring.push_back(*point);
        }
    }
    return ring;
}

std::vector<TransformGizmo::ShownAxis> TransformGizmo::shownAxes() const {
    std::vector<ShownAxis> shown;
    const std::optional<Point> middle = centre();
    if (!middle) {
        return shown;
    }
    const Point at = middle.value_or(Point{});
    const Vector3 target = m_target.value_or(Vector3{});
    const std::array<std::optional<Point>, 3> units = axisUnits(at, target);
    // How many DIPs a world unit takes near the target, the most of the three axes: the rings'
    // world radius comes from it, so that they keep their size on screen.
    float dipsPerUnit = 0.0F;
    for (const std::optional<Point>& unit : units) {
        dipsPerUnit = std::max(dipsPerUnit, lengthOf(unit.value_or(Point{})));
    }
    if (dipsPerUnit <= kEndOn) {
        return shown;
    }
    for (std::size_t i = 0; i < kAxes.size(); ++i) {
        if (!units.at(i).has_value()) {
            continue;
        }
        const Point unit = units.at(i).value_or(Point{});
        const float length = lengthOf(unit);
        if (m_mode != GizmoMode::Rotate && length <= kEndOn) {
            continue; // Seen end on: no arrow to take.
        }
        ShownAxis axis{.axis = kAxes.at(i),
                       .unit = unit,
                       .end = length > kEndOn ? along(at, unit, m_style.length / length) : at,
                       .ring = {},
                       .turn = 1.0F};
        if (m_mode == GizmoMode::Rotate) {
            axis.ring = ringOf(i, target, m_style.length / dipsPerUnit);
            axis.turn = turnOf(axis.ring, at);
        }
        shown.push_back(std::move(axis));
    }
    return shown;
}

std::optional<std::optional<GizmoAxis>> TransformGizmo::handleAt(Point position) const {
    const std::optional<Point> middle = centre();
    if (!middle) {
        return std::nullopt;
    }
    std::optional<std::optional<GizmoAxis>> best;
    float nearest = m_style.reach;
    if (m_mode == GizmoMode::Scale &&
        inside(squareAround(*middle, m_style.headSize * kBoxShare * 1.5F), position)) {
        return std::optional<GizmoAxis>{};
    }
    for (const ShownAxis& shown : shownAxes()) {
        float distance = nearest + 1.0F;
        if (m_mode == GizmoMode::Rotate) {
            for (std::size_t i = 1; i < shown.ring.size(); ++i) {
                distance = std::min(
                    distance, distanceToSegment(position, shown.ring.at(i - 1), shown.ring.at(i)));
            }
        } else {
            const Point direction = minus(shown.end, *middle);
            distance = std::min(
                distanceToSegment(position, along(*middle, direction, kInnerGap), shown.end),
                lengthOf(minus(position, shown.end)) - (m_style.headSize / 2.0F));
        }
        if (distance <= nearest) {
            nearest = distance;
            best = std::optional<GizmoAxis>{shown.axis};
        }
    }
    return best;
}

std::optional<Point> TransformGizmo::grabPoint(std::optional<GizmoAxis> axis) const {
    const std::optional<Point> middle = centre();
    if (!middle) {
        return std::nullopt;
    }
    if (!axis) {
        return m_mode == GizmoMode::Scale ? middle : std::nullopt;
    }
    for (const ShownAxis& shown : shownAxes()) {
        if (shown.axis != *axis) {
            continue;
        }
        if (m_mode != GizmoMode::Rotate) {
            const Point direction = minus(shown.end, *middle);
            return along(*middle, direction, 0.6F);
        }
        // The ring's point farthest from the middle, where it is easiest to tell from the others.
        const auto farthest = std::ranges::max_element(
            shown.ring, {}, [&middle](Point point) { return lengthOf(minus(point, *middle)); });
        return farthest != shown.ring.end() ? std::optional{*farthest} : std::nullopt;
    }
    return std::nullopt;
}

GizmoEdit TransformGizmo::editFor(const Drag& drag, Point to) const {
    GizmoEdit edit{.mode = m_mode, .axis = drag.axis, .amount = 0.0F};
    const Point moved = minus(to, drag.from);
    switch (m_mode) {
    case GizmoMode::Move: {
        const float length = lengthOf(drag.unit);
        edit.amount = length > kEndOn ? dot(moved, drag.unit) / (length * length) : 0.0F;
        edit.amount = drag.snap ? snapped(edit.amount, m_snap.move) : edit.amount;
        break;
    }
    case GizmoMode::Rotate:
        edit.amount = drag.swept * drag.turn;
        edit.amount = drag.snap ? snapped(edit.amount, m_snap.rotate) : edit.amount;
        break;
    case GizmoMode::Scale: {
        const float length = lengthOf(drag.unit);
        float pulled = (moved.x - moved.y) / std::numbers::sqrt2_v<float>; // Up and right: bigger.
        if (drag.axis) {
            pulled = length > kEndOn ? dot(moved, drag.unit) / length : 0.0F;
        }
        const float change = pulled / m_style.length;
        edit.amount = 1.0F + (drag.snap ? snapped(change, m_snap.scale) : change);
        edit.amount = std::max(edit.amount, 0.01F);
        break;
    }
    }
    return edit;
}

core::Reply TransformGizmo::onPress(const core::PointerDown& down) {
    const std::optional<std::optional<GizmoAxis>> handle = handleAt(down.position);
    const std::optional<Point> middle = centre();
    if (!handle || !middle) {
        return core::Reply::unhandled();
    }
    const std::optional<GizmoAxis> axis = handle.value_or(std::nullopt);
    Drag drag{.axis = axis,
              .from = down.position,
              .snap = m_snapping || commandHeld(down.modifiers),
              .centre = *middle,
              .unit = {},
              .turn = 1.0F,
              .lastAngle = std::atan2(down.position.y - middle->y, down.position.x - middle->x),
              .swept = 0.0F};
    for (const ShownAxis& shown : shownAxes()) {
        if (axis == shown.axis) {
            drag.unit = shown.unit;
            drag.turn = shown.turn;
        }
    }
    m_drag = drag;
    if (m_onBegin) {
        m_onBegin(m_mode, drag.axis);
    }
    invalidate();
    return core::Reply::handled().capturePointer().focus(Widget::handle());
}

core::Reply TransformGizmo::onMove(const core::PointerMove& move) {
    if (!m_drag) {
        const std::optional<std::optional<GizmoAxis>> hovered = handleAt(move.position);
        if (hovered != m_hovered) {
            m_hovered = hovered;
            invalidate();
        }
        return core::Reply::unhandled();
    }
    const float angle =
        std::atan2(move.position.y - m_drag->centre.y, move.position.x - m_drag->centre.x);
    m_drag->swept += std::remainder(angle - m_drag->lastAngle, 2.0F * std::numbers::pi_v<float>);
    m_drag->lastAngle = angle;
    if (m_onChange) {
        m_onChange(editFor(*m_drag, move.position));
    }
    return core::Reply::handled();
}

core::Reply TransformGizmo::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<core::PointerDown>(&intent);
        down != nullptr && down->button == platform::PointerButton::Primary && !m_drag) {
        return onPress(*down);
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        return onMove(*move);
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && up->button == platform::PointerButton::Primary && m_drag) {
        end(true);
        return core::Reply::handled().releasePointer();
    }
    if (std::holds_alternative<core::Cancel>(intent) && m_drag) {
        if (m_onChange) {
            m_onChange(GizmoEdit{.mode = m_mode,
                                 .axis = m_drag->axis,
                                 .amount = m_mode == GizmoMode::Scale ? 1.0F : 0.0F});
        }
        end(false);
        return core::Reply::handled().releasePointer();
    }
    if (std::holds_alternative<core::PointerLeave>(intent) && m_hovered) {
        m_hovered.reset();
        invalidate();
    }
    return core::Reply::unhandled();
}

void TransformGizmo::end(bool stands) {
    m_drag.reset();
    invalidate();
    if (m_onEnd) {
        m_onEnd(stands);
    }
}

std::optional<platform::CursorShape> TransformGizmo::cursor(Point position) const {
    return m_drag || handleAt(position) ? std::optional{platform::CursorShape::PointingHand}
                                        : std::nullopt;
}

bool TransformGizmo::hitTest(Point position) const {
    return m_drag.has_value() || handleAt(position).has_value();
}

render::Color TransformGizmo::colorOf(std::optional<GizmoAxis> axis) const {
    const bool active = m_drag ? m_drag->axis == axis : m_hovered == std::optional{axis};
    if (active) {
        return m_style.activeColor;
    }
    return axis ? m_style.axisColors.at(static_cast<std::size_t>(*axis)) : m_style.allColor;
}

void TransformGizmo::paintAxis(render::Painter& painter, Point middle,
                               const ShownAxis& shown) const {
    const render::Color color = colorOf(shown.axis);
    const render::StrokeStyle line{
        .width = m_style.lineWidth, .cap = render::LineCap::Round, .join = render::LineJoin::Round};
    if (m_mode == GizmoMode::Rotate) {
        render::Path ring;
        ring.addPolygon(shown.ring, false);
        painter.strokePath(ring, line, color);
        return;
    }
    const Point direction = minus(shown.end, middle);
    const float length = lengthOf(direction);
    const Point unit{.x = direction.x / length, .y = direction.y / length};
    const float head = m_style.headSize;
    const Point neck = m_mode == GizmoMode::Move ? along(shown.end, unit, -head) : shown.end;
    render::Path shaft;
    shaft.moveTo(along(middle, direction, kInnerGap)).lineTo(neck);
    painter.strokePath(shaft, line, color);
    if (m_mode == GizmoMode::Move) {
        const Point side{.x = -unit.y * head * 0.45F, .y = unit.x * head * 0.45F};
        render::Path arrow;
        arrow.moveTo(shown.end)
            .lineTo({.x = neck.x + side.x, .y = neck.y + side.y})
            .lineTo({.x = neck.x - side.x, .y = neck.y - side.y})
            .close();
        painter.fillPath(arrow, color);
    } else {
        painter.fillRect(squareAround(shown.end, head * kBoxShare), color);
    }
}

void TransformGizmo::paint(render::Painter& painter) const {
    const std::optional<Point> middle = centre();
    if (!middle) {
        return;
    }
    for (const ShownAxis& shown : shownAxes()) {
        paintAxis(painter, *middle, shown);
    }
    if (m_mode == GizmoMode::Scale) {
        painter.fillRect(squareAround(*middle, m_style.headSize * kBoxShare),
                         colorOf(std::nullopt));
    }
}

core::AutomationInfo TransformGizmo::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Group,
                                .name = std::string{verbOf(m_mode)} + " tool",
                                .state = {.hidden = !centre().has_value()},
                                .actions = {}};
}

std::vector<core::AutomationPart> TransformGizmo::automationParts() const {
    std::vector<core::AutomationPart> parts;
    std::vector<std::optional<GizmoAxis>> handles{GizmoAxis::X, GizmoAxis::Y, GizmoAxis::Z};
    if (m_mode == GizmoMode::Scale) {
        handles.emplace_back(std::nullopt);
    }
    for (const std::optional<GizmoAxis> axis : handles) {
        const std::optional<Point> grab = grabPoint(axis);
        if (!grab) {
            continue;
        }
        std::string name = std::string{verbOf(m_mode)} + " ";
        name += axis ? std::string{static_cast<char>(segmentOf(axis)[0] - 'a' + 'A')} : "all";
        parts.push_back(
            core::AutomationPart{.segment = segmentOf(axis),
                                 .info = {.role = core::AutomationRole::Button,
                                          .name = std::move(name),
                                          .state = {.selected = m_drag && m_drag->axis == axis},
                                          .actions = {"drag"}},
                                 .bounds = fromRoot(squareAround(*grab, 2.0F * m_style.reach)),
                                 .children = {}});
    }
    return parts;
}

} // namespace coil::widgets
