#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/number_range.hpp>
#include <coil/widgets/slider.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>
#include <variant>

namespace coil::widgets {

using foundation::Point;
using foundation::Rect;
using foundation::Size;

namespace {

/// The part of `content` a bar `height` high takes, centred.
Rect bar(Rect content, float height) {
    return Rect{.origin = {.x = content.left(),
                           .y = content.top() + ((content.size.height - height) / 2.0F)},
                .size = {.width = content.size.width, .height = height}};
}

} // namespace

Slider::Slider(core::UiContext& context, NumberRange range, double value, SliderStyle style)
    : Widget(context)
    , m_range{range}
    , m_style{style}
    , m_value{range.isValid() ? range.fit(value) : range.min} {
    COIL_EXPECTS(range.isValid() && range.min < range.max && std::isfinite(range.min) &&
                 std::isfinite(range.max));
    setFocusable(true);
}

void Slider::setValue(double value) {
    if (m_draggedFrom) {
        return;
    }
    if (const double next = m_range.fit(value); next != m_value) {
        m_value = next;
        invalidate();
    }
}

void Slider::setOnChange(std::function<void(double)> onChange) {
    m_onChange = std::move(onChange);
}

void Slider::setOnCommit(std::function<void(double)> onCommit) {
    m_onCommit = std::move(onCommit);
}

float Slider::trackStart() const {
    return contentBounds().left() + m_style.thumbRadius;
}

float Slider::trackLength() const {
    return std::max(contentBounds().size.width - (2.0F * m_style.thumbRadius), 1.0F);
}

Point Slider::thumbCenter() const {
    const double share = (m_value - m_range.min) / (m_range.max - m_range.min);
    const Rect content = contentBounds();
    return Point{.x = trackStart() + (trackLength() * static_cast<float>(share)),
                 .y = content.top() + (content.size.height / 2.0F)};
}

double Slider::valueAt(float x) const {
    const double share = std::clamp((x - trackStart()) / trackLength(), 0.0F, 1.0F);
    return m_range.min + (share * (m_range.max - m_range.min));
}

void Slider::change(double value) {
    const double next = m_range.fit(value);
    if (next == m_value) {
        return;
    }
    m_value = next;
    invalidate();
    if (m_onChange) {
        m_onChange(m_value);
    }
}

void Slider::commit(double before) const {
    if (m_value != before && m_onCommit) {
        m_onCommit(m_value);
    }
}

bool Slider::cancelDrag() {
    const std::optional<double> from = std::exchange(m_draggedFrom, std::nullopt);
    if (from) {
        change(*from);
    }
    return from.has_value();
}

void Slider::enabledChanged() {
    if (!isEnabled()) {
        static_cast<void>(cancelDrag());
    }
}

core::Reply Slider::onKey(const core::Intent& intent) {
    const double before = m_value;
    const double step = m_range.step > 0.0 ? m_range.step : (m_range.max - m_range.min) / 100.0;
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        if (navigate->direction == core::NavigationDirection::Left) {
            change(m_value - step);
        } else if (navigate->direction == core::NavigationDirection::Right) {
            change(m_value + step);
        } else {
            return core::Reply::unhandled();
        }
    } else if (const auto* edit = std::get_if<core::Edit>(&intent)) {
        if (edit->action == core::EditAction::MoveLineStart) {
            change(m_range.min);
        } else if (edit->action == core::EditAction::MoveLineEnd) {
            change(m_range.max);
        } else {
            return core::Reply::unhandled();
        }
    } else {
        return core::Reply::unhandled();
    }
    commit(before);
    return core::Reply::handled();
}

core::Reply Slider::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::FocusGained>(intent) ||
        std::holds_alternative<core::FocusLost>(intent)) {
        m_focused = std::holds_alternative<core::FocusGained>(intent);
        invalidate();
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent);
        down != nullptr && down->button == platform::PointerButton::Primary) {
        m_draggedFrom = m_value;
        change(valueAt(down->position.x));
        return core::Reply::handled().capturePointer();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent);
        move != nullptr && m_draggedFrom) {
        change(valueAt(move->position.x));
        return core::Reply::handled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && up->button == platform::PointerButton::Primary) {
        if (const std::optional<double> from = std::exchange(m_draggedFrom, std::nullopt)) {
            commit(*from);
        }
        return core::Reply::handled().releasePointer();
    }
    if (std::holds_alternative<core::Cancel>(intent)) {
        return cancelDrag() ? core::Reply::handled() : core::Reply::unhandled();
    }
    return onKey(intent);
}

Size Slider::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(
        Size{.width = m_style.width,
             .height = std::max(2.0F * m_style.thumbRadius, m_style.trackHeight)});
}

void Slider::paint(render::Painter& painter) const {
    const render::CornerRadii radii = render::CornerRadii::all(m_style.trackHeight / 2.0F);
    const Point thumb = thumbCenter();
    Rect track = bar(contentBounds(), m_style.trackHeight);
    painter.fillRoundedRect(track, radii, m_style.track);
    track.size.width = thumb.x - track.left();
    painter.fillRoundedRect(track, radii, isEnabled() ? m_style.fill : m_style.disabled);
    const float radius = m_style.thumbRadius;
    const Rect knob{.origin = {.x = thumb.x - radius, .y = thumb.y - radius},
                    .size = {.width = 2.0F * radius, .height = 2.0F * radius}};
    const render::CornerRadii round = render::CornerRadii::all(radius);
    painter.fillRoundedRect(knob, round, isEnabled() ? m_style.thumb : m_style.disabled);
    if (m_focused && isEnabled()) {
        painter.strokeBorder(knob, round, 2.0F, m_style.focusRing);
    }
}

core::AutomationInfo Slider::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::Slider,
        .value = m_value,
        .state = core::AutomationState{.enabled = isEnabled(), .focused = m_focused},
        .actions = {}};
}

ProgressBar::ProgressBar(core::UiContext& context, ProgressBarStyle style)
    : Widget(context)
    , m_style{style} {}

void ProgressBar::setFraction(float fraction) {
    COIL_EXPECTS(!std::isnan(fraction));
    if (const float next = std::clamp(fraction, 0.0F, 1.0F); next != m_fraction) {
        m_fraction = next;
        invalidate();
    }
}

Size ProgressBar::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(Size{.width = m_style.width, .height = m_style.height});
}

void ProgressBar::paint(render::Painter& painter) const {
    Rect track = bar(contentBounds(), std::min(m_style.height, contentBounds().size.height));
    const render::CornerRadii radii = render::CornerRadii::all(track.size.height / 2.0F);
    painter.fillRoundedRect(track, radii, m_style.track);
    if (m_fraction > 0.0F) {
        track.size.width *= m_fraction;
        painter.fillRoundedRect(track, radii, m_style.fill);
    }
}

core::AutomationInfo ProgressBar::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Group,
                                .value = static_cast<double>(m_fraction),
                                .state = {},
                                .actions = {}};
}

} // namespace coil::widgets
