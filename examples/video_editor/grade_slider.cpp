#include "grade_slider.hpp"

#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace video_editor {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;
using coil::render::GradientStop;

/// How far one Navigate step moves the value: a degree, or a percent.
float stepOf(GradeChannel channel) {
    return channel == GradeChannel::Hue ? 1.0F : 0.01F;
}

} // namespace

std::string_view nameOf(GradeChannel channel) noexcept {
    switch (channel) {
    case GradeChannel::Hue:
        return "Hue";
    case GradeChannel::Saturation:
        return "Saturation";
    case GradeChannel::Lightness:
        return "Lightness";
    }
    return "";
}

GradeSlider::GradeSlider(coil::core::UiContext& context, const TextCache& text,
                         GradeChannel channel)
    : Widget(context)
    , m_text(&text)
    , m_channel(channel) {
    setFocusable(true);
}

float GradeSlider::minimum() const noexcept {
    return m_channel == GradeChannel::Hue ? -180.0F : -1.0F;
}

float GradeSlider::maximum() const noexcept {
    return m_channel == GradeChannel::Hue ? 180.0F : 1.0F;
}

void GradeSlider::setValue(float value) {
    const float clamped = std::isnan(value) ? 0.0F : std::clamp(value, minimum(), maximum());
    if (clamped != m_value) {
        m_value = clamped;
        invalidate();
    }
}

void GradeSlider::setOnChanged(std::function<void(float)> onChanged) {
    m_onChanged = std::move(onChanged);
}

std::string GradeSlider::valueText() const {
    if (m_channel == GradeChannel::Hue) {
        const auto degrees = static_cast<int>(std::lround(m_value));
        return degrees == 0 ? std::string{"0°"} : std::format("{:+}°", degrees);
    }
    const auto percent = static_cast<int>(std::lround(m_value * 100.0F));
    return percent == 0 ? std::string{"0%"} : std::format("{:+}%", percent);
}

Rect GradeSlider::trackBounds() const noexcept {
    const Rect area = contentBounds();
    return Rect{.origin = {.x = area.left() + kThumbRadius,
                           .y = area.bottom() - kThumbRadius - (kTrackHeight / 2.0F)},
                .size = {.width = std::max(0.0F, area.size.width - (2.0F * kThumbRadius)),
                         .height = kTrackHeight}};
}

float GradeSlider::xOf(float value) const noexcept {
    const Rect track = trackBounds();
    return track.left() + (track.size.width * (value - minimum()) / (maximum() - minimum()));
}

float GradeSlider::valueAt(float x) const noexcept {
    const Rect track = trackBounds();
    if (!(track.size.width > 0.0F)) {
        return 0.0F;
    }
    const float t = std::clamp((x - track.left()) / track.size.width, 0.0F, 1.0F);
    return minimum() + (t * (maximum() - minimum()));
}

void GradeSlider::choose(float value) {
    const float step = stepOf(m_channel);
    const float before = m_value;
    setValue(std::round(value / step) * step);
    if (m_value != before && m_onChanged) {
        m_onChanged(m_value);
    }
}

coil::core::Reply GradeSlider::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        if (down->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        m_dragging = true;
        choose(valueAt(down->position.x));
        invalidate();
        return coil::core::Reply::handled().capturePointer();
    }
    if (const auto* move = std::get_if<coil::core::PointerMove>(&intent)) {
        if (!m_dragging) {
            return coil::core::Reply::unhandled();
        }
        choose(valueAt(move->position.x));
        return coil::core::Reply::handled();
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent)) {
        if (!m_dragging || up->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        m_dragging = false;
        invalidate();
        return coil::core::Reply::handled().releasePointer();
    }
    if (const auto* navigate = std::get_if<coil::core::Navigate>(&intent)) {
        using coil::core::NavigationDirection;
        if (navigate->direction == NavigationDirection::Left ||
            navigate->direction == NavigationDirection::Right) {
            const float sign = navigate->direction == NavigationDirection::Right ? 1.0F : -1.0F;
            choose(m_value + (sign * stepOf(m_channel)));
            return coil::core::Reply::handled();
        }
        return coil::core::Reply::unhandled();
    }
    if (std::holds_alternative<coil::core::Activate>(intent)) {
        choose(0.0F);
        return coil::core::Reply::handled();
    }
    if (std::holds_alternative<coil::core::FocusGained>(intent) ||
        std::holds_alternative<coil::core::FocusLost>(intent)) {
        m_focused = std::holds_alternative<coil::core::FocusGained>(intent);
        invalidate();
        return coil::core::Reply::handled();
    }
    return coil::core::Reply::unhandled();
}

coil::foundation::Size
GradeSlider::measureContent(const coil::layout::BoxConstraints& constraints) {
    return constraints.constrain(coil::foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 200.0F,
        .height = kHeight});
}

coil::render::Paint GradeSlider::trackPaint() const {
    const Rect track = trackBounds();
    const Point start{.x = track.left(), .y = track.top()};
    const Point end{.x = track.right(), .y = track.top()};
    std::vector<GradientStop> stops;
    switch (m_channel) {
    case GradeChannel::Hue:
        // Hue shifts from -180 to 180 degrees: what red turns into at each value.
        stops = {{.offset = 0.0F, .color = Color::fromHex(0x00FFFFFFU)},
                 {.offset = 1.0F / 6.0F, .color = Color::fromHex(0x0000FFFFU)},
                 {.offset = 2.0F / 6.0F, .color = Color::fromHex(0xFF00FFFFU)},
                 {.offset = 0.5F, .color = Color::fromHex(0xFF0000FFU)},
                 {.offset = 4.0F / 6.0F, .color = Color::fromHex(0xFFFF00FFU)},
                 {.offset = 5.0F / 6.0F, .color = Color::fromHex(0x00FF00FFU)},
                 {.offset = 1.0F, .color = Color::fromHex(0x00FFFFFFU)}};
        break;
    case GradeChannel::Saturation:
        stops = {{.offset = 0.0F, .color = Color::fromHex(0x808080FFU)},
                 {.offset = 0.5F, .color = Color::fromHex(0xC08060FFU)},
                 {.offset = 1.0F, .color = Color::fromHex(0xFF7A00FFU)}};
        break;
    case GradeChannel::Lightness:
        stops = {{.offset = 0.0F, .color = Color::fromHex(0x000000FFU)},
                 {.offset = 0.5F, .color = Color::fromHex(0x808080FFU)},
                 {.offset = 1.0F, .color = Color::fromHex(0xFFFFFFFFU)}};
        break;
    }
    return coil::render::LinearGradient{.start = start, .end = end, .stops = std::move(stops)};
}

void GradeSlider::paint(coil::render::Painter& painter) const {
    const Rect area = contentBounds();
    if (const coil::render::MeasuredText* name = m_text->text(nameOf(m_channel))) {
        painter.drawGlyphRun(Point{.x = area.left(), .y = area.top() + name->baseline}, name->run,
                             theme::kDimText);
    }
    if (const coil::render::MeasuredText* value = m_text->text(valueText())) {
        painter.drawGlyphRun(
            Point{.x = area.right() - value->size.width, .y = area.top() + value->baseline},
            value->run, m_value == 0.0F ? theme::kDimText : theme::kText);
    }
    const Rect track = trackBounds();
    painter.fillRoundedRect(track, coil::render::CornerRadii::all(kTrackHeight / 2.0F),
                            trackPaint());
    // A tick at 0, where nothing changes.
    coil::render::Path zero;
    const float middle = xOf(0.0F);
    zero.moveTo({.x = middle, .y = track.top() - 3.0F})
        .lineTo({.x = middle, .y = track.bottom() + 3.0F});
    painter.strokePath(zero, coil::render::StrokeStyle{.width = 1.0F}, theme::kDimText);

    coil::render::Path thumb;
    thumb.addCircle({.x = xOf(m_value), .y = track.top() + (kTrackHeight / 2.0F)}, kThumbRadius);
    painter.fillPath(thumb, theme::kWhite);
    painter.strokePath(thumb,
                       coil::render::StrokeStyle{.width = m_dragging || m_focused ? 2.5F : 1.5F},
                       m_dragging || m_focused ? theme::kAccent : theme::kBorder);
}

coil::core::AutomationInfo GradeSlider::automationInfo() const {
    coil::core::AutomationInfo info;
    info.role = coil::core::AutomationRole::Slider;
    info.name = std::string{nameOf(m_channel)};
    info.value = static_cast<double>(m_value);
    info.state.focused = m_focused;
    return info;
}

} // namespace video_editor
