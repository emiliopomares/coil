#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/curve.hpp>
#include <coil/widgets/curve_editor.hpp>
#include <coil/widgets/number_range.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

using core::Reply;
using foundation::Point;
using foundation::Rect;
using foundation::Size;

/// How far from a key, a handle or the line a press still counts as on it, in DIPs.
constexpr float kReach = 8.0F;
constexpr int kLineReach = 6;
/// Lines of the grid are at least this far apart, in DIPs.
constexpr float kGridRoom = 48.0F;
/// A wheel step shows this share of the view.
constexpr double kZoomPerStep = 0.9;
/// An arrow key moves a key by this share of the view.
constexpr double kNudge = 0.01;
/// Keys stay this share of the view apart.
constexpr double kLeastGap = 0.001;

[[nodiscard]] float distance(Point a, Point b) noexcept {
    return std::hypot(a.x - b.x, a.y - b.y);
}

/// 1, 2 or 5 times a power of ten: the least that is not below `least`.
[[nodiscard]] double niceStep(double least) noexcept {
    const double power = std::pow(10.0, std::floor(std::log10(least)));
    for (const double times : {1.0, 2.0, 5.0}) {
        if (times * power >= least) {
            return times * power;
        }
    }
    return 10.0 * power;
}

/// How many decimals tell multiples of `step` apart.
[[nodiscard]] int decimalsOf(double step) noexcept {
    return std::max(0, static_cast<int>(-std::floor(std::log10(step) + 1.0E-9)));
}

} // namespace

CurveEditor::CurveEditor(core::UiContext& context, const render::TextShaper& shaper, Curve curve,
                         CurveEditorStyle style)
    : Widget(context)
    , m_style(style)
    , m_texts(shaper, style.text.font, style.text.size)
    , m_curve(std::move(curve)) {
    setFocusable(true);
    frameAll();
}

void CurveEditor::setCurve(Curve curve) {
    if (std::holds_alternative<DragKey>(m_gesture) ||
        std::holds_alternative<DragHandle>(m_gesture) || curve == m_curve) {
        return;
    }
    m_curve = std::move(curve);
    if (m_selected && *m_selected >= m_curve.keys().size()) {
        m_selected.reset();
    }
    invalidate();
}

void CurveEditor::setRanges(NumberRange x, NumberRange y) {
    COIL_EXPECTS(x.isValid() && y.isValid());
    m_xRange = x;
    m_yRange = y;
}

void CurveEditor::setView(CurveView view) {
    COIL_EXPECTS(std::isfinite(view.left) && std::isfinite(view.right) &&
                 std::isfinite(view.bottom) && std::isfinite(view.top));
    COIL_EXPECTS(view.left < view.right && view.bottom < view.top);
    if (view != m_view) {
        m_view = view;
        invalidate();
    }
}

void CurveEditor::frameAll() {
    const std::vector<CurveKey>& keys = m_curve.keys();
    if (keys.empty()) {
        setView({});
        return;
    }
    const auto [low, high] = std::ranges::minmax(keys, {}, &CurveKey::y);
    // Around a single key, or level ones, there is still something to see.
    const auto around = [](double from, double to) {
        const double room = to > from ? (to - from) * 0.1 : 0.5;
        return std::pair{from - room, to + room};
    };
    const auto [left, right] = around(keys.front().x, keys.back().x);
    const auto [bottom, top] = around(low.y, high.y);
    setView({.left = left, .right = right, .bottom = bottom, .top = top});
}

void CurveEditor::select(std::optional<std::size_t> key) {
    COIL_EXPECTS(!key || *key < m_curve.keys().size());
    if (key != m_selected) {
        m_selected = key;
        invalidate();
    }
}

// ---- What is where ----

Rect CurveEditor::area() const noexcept {
    const Rect all = contentBounds();
    const float by = m_style.padding;
    return Rect{.origin = {.x = all.left() + by, .y = all.top() + by},
                .size = {.width = std::max(all.size.width - (2.0F * by), 1.0F),
                         .height = std::max(all.size.height - (2.0F * by), 1.0F)}};
}

Point CurveEditor::toWindow(double x, double y) const noexcept {
    const Rect shown = area();
    const double along = (x - m_view.left) / (m_view.right - m_view.left);
    const double up = (y - m_view.bottom) / (m_view.top - m_view.bottom);
    return Point{.x = shown.left() + (static_cast<float>(along) * shown.size.width),
                 .y = shown.bottom() - (static_cast<float>(up) * shown.size.height)};
}

double CurveEditor::xAt(float window) const noexcept {
    const Rect shown = area();
    return std::lerp(m_view.left, m_view.right,
                     static_cast<double>((window - shown.left()) / shown.size.width));
}

double CurveEditor::yAt(float window) const noexcept {
    const Rect shown = area();
    return std::lerp(m_view.bottom, m_view.top,
                     static_cast<double>((shown.bottom() - window) / shown.size.height));
}

std::optional<std::size_t> CurveEditor::keyAt(Point window) const {
    const std::vector<CurveKey>& keys = m_curve.keys();
    std::optional<std::size_t> nearest;
    float least = kReach;
    for (std::size_t index = 0; index < keys.size(); ++index) {
        const float away = distance(toWindow(keys.at(index).x, keys.at(index).y), window);
        if (away <= least) {
            least = away;
            nearest = index;
        }
    }
    return nearest;
}

std::optional<Point> CurveEditor::handle(bool right) const {
    const std::vector<CurveKey>& keys = m_curve.keys();
    if (!m_selected || (right ? *m_selected + 1 >= keys.size() : *m_selected == 0) ||
        keys.at(right ? *m_selected : *m_selected - 1).shape != CurveShape::Smooth) {
        return std::nullopt;
    }
    const CurveKey& key = keys.at(*m_selected);
    // Along the slope as it is drawn, always as long.
    const Point from = toWindow(key.x, key.y);
    const double ahead = (m_view.right - m_view.left) * (right ? 1.0 : -1.0);
    const Point to = toWindow(key.x + ahead, key.y + (m_curve.slopeAt(*m_selected) * ahead));
    const float share = m_style.handleLength / std::max(distance(from, to), 1.0F);
    return Point{.x = std::lerp(from.x, to.x, share), .y = std::lerp(from.y, to.y, share)};
}

std::optional<bool> CurveEditor::handleAt(Point window) const {
    for (const bool right : {true, false}) {
        if (const std::optional<Point> end = handle(right);
            end && distance(*end, window) <= kReach) {
            return right;
        }
    }
    return std::nullopt;
}

bool CurveEditor::isOnLine(Point window) const {
    const Rect shown = area();
    if (m_curve.keys().empty() || window.x < shown.left() || window.x > shown.right()) {
        return false;
    }
    // Near a steep part the line is close to the side rather than above or below.
    for (int aside = -kLineReach; aside <= kLineReach; ++aside) {
        const double x = xAt(window.x + static_cast<float>(aside));
        if (distance(toWindow(x, m_curve.at(x)), window) <= static_cast<float>(kLineReach)) {
            return true;
        }
    }
    return false;
}

std::optional<CurveKey> CurveEditor::placed(std::size_t index, CurveKey key) const {
    const std::vector<CurveKey>& keys = m_curve.keys();
    const double gap = (m_view.right - m_view.left) * kLeastGap;
    double least = m_xRange.min;
    double most = m_xRange.max;
    if (index > 0) {
        least = std::max(least, keys.at(index - 1).x + gap);
    }
    if (index + 1 < keys.size()) {
        most = std::min(most, keys.at(index + 1).x - gap);
    }
    if (least > most) {
        return std::nullopt;
    }
    key.x = std::clamp(m_xRange.fit(key.x), least, most);
    key.y = m_yRange.fit(key.y);
    return key;
}

// ---- Changes by the user ----

void CurveEditor::choose(std::optional<std::size_t> key) {
    if (key != m_selected) {
        select(key);
        if (m_onSelect) {
            m_onSelect(m_selected);
        }
    }
}

void CurveEditor::change(Curve curve) {
    if (curve == m_curve) {
        return;
    }
    m_curve = std::move(curve);
    invalidate();
    if (m_onChange) {
        m_onChange(m_curve);
    }
}

void CurveEditor::commit(const Curve& before) const {
    if (before != m_curve && m_onCommit) {
        m_onCommit(m_curve);
    }
}

bool CurveEditor::cancelDrag() {
    const auto gesture = std::exchange(m_gesture, std::monostate{});
    const auto* const key = std::get_if<DragKey>(&gesture);
    const auto* const slope = std::get_if<DragHandle>(&gesture);
    if (key == nullptr && slope == nullptr) {
        return false;
    }
    const Curve& before = key != nullptr ? key->before : slope->before;
    if (before.keys().size() != m_curve.keys().size()) {
        choose(std::nullopt); // The drag had added the key.
    }
    change(before);
    return true;
}

void CurveEditor::enabledChanged() {
    if (!isEnabled()) {
        static_cast<void>(cancelDrag());
    }
}

void CurveEditor::removeSelected() {
    if (!m_selected || m_curve.keys().size() < 2) {
        return;
    }
    const Curve before = m_curve;
    Curve next = m_curve;
    next.remove(*m_selected);
    choose(std::nullopt);
    change(std::move(next));
    commit(before);
}

void CurveEditor::moveSelected(double x, double y) {
    if (!m_selected) {
        return;
    }
    CurveKey key = m_curve.keys().at(*m_selected);
    key.x = x;
    key.y = y;
    if (const std::optional<CurveKey> to = placed(*m_selected, key)) {
        Curve next = m_curve;
        next.set(*m_selected, *to);
        change(std::move(next));
    }
}

// ---- Input ----

Reply CurveEditor::onPress(Point at) {
    if (const std::optional<bool> right = handleAt(at)) {
        m_gesture = DragHandle{.before = m_curve, .isRight = *right};
        return Reply::handled().capturePointer();
    }
    const Curve before = m_curve;
    std::optional<std::size_t> key = keyAt(at);
    if (!key && isOnLine(at)) {
        const double x = xAt(at.x);
        const std::vector<CurveKey>& keys = m_curve.keys();
        const auto next = std::ranges::upper_bound(keys, x, {}, &CurveKey::x);
        // The stretch it divides keeps its shape on both sides.
        CurveKey made{.x = m_xRange.fit(x), .y = m_yRange.fit(m_curve.at(x)), .slope = {}};
        made.shape = next != keys.begin() ? std::prev(next)->shape : next->shape;
        Curve with = m_curve;
        key = with.add(made);
        choose(std::nullopt); // The old index would name another key.
        change(std::move(with));
    }
    choose(key);
    if (!key) {
        return Reply::handled();
    }
    const CurveKey& grabbed = m_curve.keys().at(*key);
    const Point centre = toWindow(grabbed.x, grabbed.y);
    m_gesture = DragKey{.before = before, .grab = {.x = centre.x - at.x, .y = centre.y - at.y}};
    return Reply::handled().capturePointer();
}

Reply CurveEditor::onDown(const core::PointerDown& down) {
    using platform::PointerButton;
    if (!std::holds_alternative<std::monostate>(m_gesture)) {
        return Reply::handled(); // One gesture at a time.
    }
    if (down.button == PointerButton::Primary) {
        return onPress(down.position);
    }
    if (m_isLocked) {
        return Reply::unhandled();
    }
    m_gesture = Pan{.button = down.button, .last = down.position};
    return Reply::handled().capturePointer();
}

void CurveEditor::onMove(Point at) {
    if (const auto* drag = std::get_if<DragKey>(&m_gesture)) {
        moveSelected(xAt(at.x + drag->grab.x), yAt(at.y + drag->grab.y));
    } else if (const auto* slope = std::get_if<DragHandle>(&m_gesture);
               slope != nullptr && m_selected) {
        CurveKey key = m_curve.keys().at(*m_selected);
        const Point from = toWindow(key.x, key.y);
        // Never straight up, and never over to the other side.
        const float side =
            slope->isRight ? std::max(at.x, from.x + 1.0F) : std::min(at.x, from.x - 1.0F);
        key.slope = (yAt(at.y) - key.y) / (xAt(side) - key.x);
        Curve next = m_curve;
        next.set(*m_selected, key);
        change(std::move(next));
    } else if (auto* pan = std::get_if<Pan>(&m_gesture)) {
        const double x = xAt(pan->last.x) - xAt(at.x);
        const double y = yAt(pan->last.y) - yAt(at.y);
        pan->last = at;
        setView({.left = m_view.left + x,
                 .right = m_view.right + x,
                 .bottom = m_view.bottom + y,
                 .top = m_view.top + y});
    }
}

void CurveEditor::onRelease() {
    const auto gesture = std::exchange(m_gesture, std::monostate{});
    if (const auto* key = std::get_if<DragKey>(&gesture)) {
        commit(key->before);
    } else if (const auto* slope = std::get_if<DragHandle>(&gesture)) {
        commit(slope->before);
    }
}

void CurveEditor::onScroll(const core::Scroll& scroll) {
    const double share = std::pow(kZoomPerStep, static_cast<double>(scroll.deltaY));
    const double x = xAt(scroll.position.x);
    const double y = yAt(scroll.position.y);
    const CurveView next{.left = std::lerp(x, m_view.left, share),
                         .right = std::lerp(x, m_view.right, share),
                         .bottom = std::lerp(y, m_view.bottom, share),
                         .top = std::lerp(y, m_view.top, share)};
    // So far in or out that the numbers could not tell its sides apart, it stays.
    const auto isFine = [](double from, double to) {
        const double length = to - from;
        return length > 1.0E-6 * std::max({std::abs(from), std::abs(to), 1.0E-6}) &&
               length < 1.0E12;
    };
    if (isFine(next.left, next.right) && isFine(next.bottom, next.top)) {
        setView(next);
    }
}

Reply CurveEditor::onKey(const core::Intent& intent) {
    if (!m_selected) {
        return Reply::unhandled();
    }
    if (const auto* edit = std::get_if<core::Edit>(&intent);
        edit != nullptr && (edit->action == core::EditAction::DeleteLeft ||
                            edit->action == core::EditAction::DeleteRight)) {
        removeSelected();
        return Reply::handled();
    }
    const auto* const navigate = std::get_if<core::Navigate>(&intent);
    if (navigate == nullptr) {
        return Reply::unhandled();
    }
    const double x = (m_view.right - m_view.left) * kNudge;
    const double y = (m_view.top - m_view.bottom) * kNudge;
    const Curve before = m_curve;
    const CurveKey key = m_curve.keys().at(*m_selected);
    switch (navigate->direction) {
    case core::NavigationDirection::Left:
        moveSelected(key.x - x, key.y);
        break;
    case core::NavigationDirection::Right:
        moveSelected(key.x + x, key.y);
        break;
    case core::NavigationDirection::Up:
        moveSelected(key.x, key.y + y);
        break;
    case core::NavigationDirection::Down:
        moveSelected(key.x, key.y - y);
        break;
    case core::NavigationDirection::Next:
    case core::NavigationDirection::Previous:
        return Reply::unhandled();
    }
    commit(before);
    return Reply::handled();
}

Reply CurveEditor::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::FocusGained>(intent) ||
        std::holds_alternative<core::FocusLost>(intent)) {
        m_focused = std::holds_alternative<core::FocusGained>(intent);
        invalidate();
        return Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        return onDown(*down);
    }
    const bool isIdle = std::holds_alternative<std::monostate>(m_gesture);
    if (const auto* move = std::get_if<core::PointerMove>(&intent); move != nullptr && !isIdle) {
        onMove(move->position);
        return Reply::handled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent); up != nullptr && !isIdle) {
        const auto* const pan = std::get_if<Pan>(&m_gesture);
        if (up->button != (pan != nullptr ? pan->button : platform::PointerButton::Primary)) {
            return Reply::unhandled();
        }
        onMove(up->position);
        onRelease();
        return Reply::handled().releasePointer();
    }
    if (const auto* scroll = std::get_if<core::Scroll>(&intent); scroll != nullptr && !m_isLocked) {
        onScroll(*scroll);
        return Reply::handled();
    }
    if (std::holds_alternative<core::Cancel>(intent)) {
        return cancelDrag() ? Reply::handled().releasePointer() : Reply::unhandled();
    }
    return isIdle ? onKey(intent) : Reply::unhandled();
}

std::optional<platform::CursorShape> CurveEditor::cursor(Point position) const {
    if (std::holds_alternative<Pan>(m_gesture)) {
        return platform::CursorShape::Move;
    }
    return keyAt(position) || handleAt(position) || isOnLine(position)
               ? std::optional{platform::CursorShape::PointingHand}
               : std::nullopt;
}

// ---- Layout and painting ----

Size CurveEditor::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(m_style.size);
}

void CurveEditor::paintGrid(render::Painter& painter) const {
    const Rect all = contentBounds();
    const Rect shown = area();
    const auto lines = [](double from, double to, float length) {
        const double step = niceStep((to - from) * static_cast<double>(kGridRoom / length));
        const auto first = static_cast<std::int64_t>(std::ceil(from / step));
        const auto last = static_cast<std::int64_t>(std::floor(to / step));
        std::vector<double> at;
        for (std::int64_t i = first; i <= last; ++i) {
            at.push_back(static_cast<double>(i) * step);
        }
        return std::pair{at, decimalsOf(step)};
    };
    const auto number = [&](double value, int decimals, Point at) {
        // "-0" is not a number to show.
        const double shownValue = value == 0.0 ? 0.0 : value;
        if (const render::MeasuredText* const text =
                m_texts.text(std::format("{:.{}f}", shownValue, decimals))) {
            painter.drawGlyphRun(Point{.x = at.x, .y = at.y + text->baseline}, text->run,
                                 m_style.text.color);
        }
    };
    const auto [columns, columnDecimals] = lines(m_view.left, m_view.right, shown.size.width);
    for (const double x : columns) {
        const float at = std::round(toWindow(x, 0.0).x);
        painter.fillRect(Rect{.origin = {.x = at, .y = all.top()},
                              .size = {.width = 1.0F, .height = all.size.height}},
                         m_style.grid);
        number(x, columnDecimals, {.x = at + 3.0F, .y = all.bottom() - m_style.text.size - 4.0F});
    }
    const auto [rows, rowDecimals] = lines(m_view.bottom, m_view.top, shown.size.height);
    for (const double y : rows) {
        const float at = std::round(toWindow(0.0, y).y);
        painter.fillRect(Rect{.origin = {.x = all.left(), .y = at},
                              .size = {.width = all.size.width, .height = 1.0F}},
                         m_style.grid);
        number(y, rowDecimals, {.x = all.left() + 3.0F, .y = at + 1.0F});
    }
}

void CurveEditor::paintLine(render::Painter& painter) const {
    const std::vector<CurveKey>& keys = m_curve.keys();
    if (keys.empty()) {
        return;
    }
    const Rect all = contentBounds();
    render::Path path;
    const Point first = toWindow(keys.front().x, keys.front().y);
    const Point last = toWindow(keys.back().x, keys.back().y);
    path.moveTo({.x = std::min(all.left(), first.x), .y = first.y}).lineTo(first);
    for (std::size_t index = 0; index + 1 < keys.size(); ++index) {
        const CurveKey& from = keys.at(index);
        const CurveKey& to = keys.at(index + 1);
        const Point end = toWindow(to.x, to.y);
        if (from.shape == CurveShape::Stepped) {
            path.lineTo({.x = end.x, .y = toWindow(from.x, from.y).y}).lineTo(end);
        } else if (from.shape == CurveShape::Straight) {
            path.lineTo(end);
        } else {
            // The same cubic as Curve::at, as a bezier.
            const double third = (to.x - from.x) / 3.0;
            path.cubicTo(toWindow(from.x + third, from.y + (m_curve.slopeAt(index) * third)),
                         toWindow(to.x - third, to.y - (m_curve.slopeAt(index + 1) * third)), end);
        }
    }
    path.lineTo({.x = std::max(all.right(), last.x), .y = last.y});
    painter.strokePath(
        path, render::StrokeStyle{.width = m_style.lineWidth, .join = render::LineJoin::Round},
        isEnabled() ? m_style.line : m_style.disabled);
}

void CurveEditor::paintKeys(render::Painter& painter) const {
    const auto disc = [&painter](Point at, float radius, render::Color color) {
        painter.fillRoundedRect(Rect{.origin = {.x = at.x - radius, .y = at.y - radius},
                                     .size = {.width = 2.0F * radius, .height = 2.0F * radius}},
                                render::CornerRadii::all(radius), color);
    };
    const std::vector<CurveKey>& keys = m_curve.keys();
    for (const bool right : {false, true}) {
        if (const std::optional<Point> end = handle(right); end && m_selected) {
            render::Path arm;
            arm.moveTo(toWindow(keys.at(*m_selected).x, keys.at(*m_selected).y)).lineTo(*end);
            painter.strokePath(arm, render::StrokeStyle{.width = 1.0F}, m_style.selected);
            disc(*end, m_style.keyRadius * 0.7F, m_style.selected);
        }
    }
    for (std::size_t index = 0; index < keys.size(); ++index) {
        const bool isSelected = m_selected == index;
        render::Color color = isSelected ? m_style.selected : m_style.key;
        if (!isEnabled()) {
            color = m_style.disabled;
        }
        disc(toWindow(keys.at(index).x, keys.at(index).y),
             isSelected ? m_style.keyRadius * 1.2F : m_style.keyRadius, color);
    }
}

void CurveEditor::paint(render::Painter& painter) const {
    const Rect all = contentBounds();
    const render::CornerRadii round = render::CornerRadii::all(m_style.cornerRadius);
    if (m_style.background.a > 0.0F) {
        painter.fillRoundedRect(all, round, m_style.background);
    }
    painter.pushClip(all);
    if (m_style.showsGrid) {
        paintGrid(painter);
    }
    paintLine(painter);
    paintKeys(painter);
    painter.popClip();
    if (m_focused && isEnabled()) {
        painter.strokeBorder(all, round, 1.0F, m_style.focusRing);
    }
}

core::AutomationInfo CurveEditor::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::Group,
        .value = static_cast<double>(m_curve.keys().size()),
        .state = core::AutomationState{.enabled = isEnabled(), .focused = m_focused},
        .actions = {}};
}

} // namespace coil::widgets
