#include "preview_view.hpp"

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
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/surface.hpp>
#include <coil/render/text_measure.hpp>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace video_editor {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;

Color withAlpha(Color color, float alpha) {
    color.a = alpha;
    return color;
}

Point centreOf(Rect rect) {
    return Point{.x = rect.left() + (rect.size.width / 2.0F),
                 .y = rect.top() + (rect.size.height / 2.0F)};
}

/// `rect` shrunk by `fraction` of its size, about its centre.
Rect scaled(Rect rect, float fraction) {
    const Point centre = centreOf(rect);
    const float width = rect.size.width * fraction;
    const float height = rect.size.height * fraction;
    return Rect{.origin = {.x = centre.x - (width / 2.0F), .y = centre.y - (height / 2.0F)},
                .size = {.width = width, .height = height}};
}

} // namespace

PreviewView::PreviewView(coil::core::UiContext& context, const TextCache& text)
    : Widget(context)
    , m_text(&text) {}

void PreviewView::setFrame(std::optional<coil::render::SurfaceId> surface,
                           coil::render::SurfaceSize size) {
    m_surface = surface;
    if (size.width > 0 && size.height > 0) {
        m_size = size;
    }
    invalidate();
}

void PreviewView::setTimecode(std::string timecode) {
    if (timecode != m_timecode) {
        m_timecode = std::move(timecode);
        invalidate();
    }
}

Rect PreviewView::frameBounds() const noexcept {
    const Rect area = contentBounds();
    const float aspect = static_cast<float>(m_size.width) / static_cast<float>(m_size.height);
    float width = area.size.width;
    float height = width / aspect;
    if (height > area.size.height) {
        height = area.size.height;
        width = height * aspect;
    }
    return Rect{.origin = {.x = area.left() + ((area.size.width - width) / 2.0F),
                           .y = area.top() + ((area.size.height - height) / 2.0F)},
                .size = {.width = width, .height = height}};
}

coil::foundation::Size
PreviewView::measureContent(const coil::layout::BoxConstraints& constraints) {
    return constraints.constrain(coil::foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 640.0F,
        .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 360.0F});
}

void PreviewView::paint(coil::render::Painter& painter) const {
    const Rect area = contentBounds();
    painter.fillRect(area, theme::kCanvas);
    const Rect frame = frameBounds();
    painter.fillRect(frame, theme::kBlack);
    if (m_surface) {
        painter.drawSurface(frame, *m_surface);
    }
    // Rule-of-thirds guides and the title-safe frame (90%), dashed.
    coil::render::StrokeStyle guide{.width = 1.0F};
    guide.dashes = {6.0F, 4.0F};
    const Color guideColor = withAlpha(theme::kWhite, 0.25F);
    for (const float third : {1.0F / 3.0F, 2.0F / 3.0F}) {
        coil::render::Path lines;
        const float x = frame.left() + (frame.size.width * third);
        const float y = frame.top() + (frame.size.height * third);
        lines.moveTo({.x = x, .y = frame.top()}).lineTo({.x = x, .y = frame.bottom()});
        lines.moveTo({.x = frame.left(), .y = y}).lineTo({.x = frame.right(), .y = y});
        painter.strokePath(lines, guide, guideColor);
    }
    coil::render::Path safe;
    safe.addRoundedRect(scaled(frame, 0.9F), coil::render::CornerRadii::all(4.0F));
    painter.strokePath(safe, guide, guideColor);

    if (const coil::render::MeasuredText* code = m_text->text(m_timecode)) {
        constexpr float kPad = 6.0F;
        const Rect badge{
            .origin = {.x = frame.left() + 10.0F,
                       .y = frame.bottom() - code->size.height - (2.0F * kPad) - 10.0F},
            .size = {.width = code->size.width + (2.0F * kPad),
                     .height = code->size.height + (2.0F * kPad)}};
        painter.fillRoundedRect(badge, coil::render::CornerRadii::all(5.0F),
                                withAlpha(theme::kBlack, 0.6F));
        painter.drawGlyphRun(
            Point{.x = badge.left() + kPad, .y = badge.top() + kPad + code->baseline}, code->run,
            theme::kText);
    }
}

coil::core::AutomationInfo PreviewView::automationInfo() const {
    coil::core::AutomationInfo info;
    info.role = coil::core::AutomationRole::Image;
    info.name = "Preview";
    info.value = m_timecode;
    return info;
}

std::string_view nameOf(Icon icon) noexcept {
    switch (icon) {
    case Icon::ToStart:
        return "Go to start";
    case Icon::Play:
        return "Play";
    case Icon::Pause:
        return "Pause";
    case Icon::ToEnd:
        return "Go to end";
    }
    return {};
}

IconButton::IconButton(coil::core::UiContext& context, Icon icon)
    : Widget(context)
    , m_icon(icon) {
    setFocusable(true);
}

void IconButton::setIcon(Icon icon) {
    if (icon != m_icon) {
        m_icon = icon;
        invalidate();
    }
}

void IconButton::setOnClick(std::function<void()> onClick) {
    m_onClick = std::move(onClick);
}

coil::core::Reply IconButton::onIntent(const coil::core::RoutedIntent& event) {
    const coil::core::Intent& intent = event.intent();
    const auto inside = [this](Point at) {
        const Rect area = contentBounds();
        return at.x >= area.left() && at.x < area.right() && at.y >= area.top() &&
               at.y < area.bottom();
    };
    if (const auto* down = std::get_if<coil::core::PointerDown>(&intent)) {
        if (down->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        m_pressed = true;
        invalidate();
        return coil::core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<coil::core::PointerUp>(&intent)) {
        if (!m_pressed || up->button != coil::platform::PointerButton::Primary) {
            return coil::core::Reply::unhandled();
        }
        m_pressed = false;
        invalidate();
        if (inside(up->position) && m_onClick) {
            m_onClick();
        }
        return coil::core::Reply::handled().releasePointer();
    }
    if (std::holds_alternative<coil::core::Activate>(intent)) {
        if (m_onClick) {
            m_onClick();
        }
        return coil::core::Reply::handled();
    }
    if (std::holds_alternative<coil::core::PointerEnter>(intent) ||
        std::holds_alternative<coil::core::PointerLeave>(intent)) {
        m_hovered = std::holds_alternative<coil::core::PointerEnter>(intent);
        invalidate();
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

coil::foundation::Size IconButton::measureContent(const coil::layout::BoxConstraints& constraints) {
    return constraints.constrain(coil::foundation::Size{.width = kSize, .height = kSize});
}

void IconButton::paint(coil::render::Painter& painter) const {
    const Rect area = contentBounds();
    const Point c = centreOf(area);
    const float r = std::min(area.size.width, area.size.height) / 2.0F;
    coil::render::Path disc;
    disc.addCircle(c, r);
    Color fill = theme::kPanelRaised;
    if (m_pressed) {
        fill = theme::kPressed;
    } else if (m_hovered) {
        fill = theme::kHover;
    }
    painter.fillPath(disc, fill);
    if (m_focused) {
        painter.strokePath(disc, coil::render::StrokeStyle{.width = 1.5F}, theme::kText);
    }
    const float s = r * 0.42F; // half the icon's size
    coil::render::Path icon;
    switch (m_icon) {
    case Icon::Play:
        icon.moveTo({.x = c.x - (s * 0.7F), .y = c.y - s})
            .lineTo({.x = c.x + s, .y = c.y})
            .lineTo({.x = c.x - (s * 0.7F), .y = c.y + s})
            .close();
        break;
    case Icon::Pause:
        icon.addRoundedRect(Rect{.origin = {.x = c.x - (s * 0.8F), .y = c.y - s},
                                 .size = {.width = s * 0.55F, .height = 2.0F * s}},
                            coil::render::CornerRadii::all(1.5F));
        icon.addRoundedRect(Rect{.origin = {.x = c.x + (s * 0.25F), .y = c.y - s},
                                 .size = {.width = s * 0.55F, .height = 2.0F * s}},
                            coil::render::CornerRadii::all(1.5F));
        break;
    case Icon::ToStart:
    case Icon::ToEnd: {
        const float dir = m_icon == Icon::ToEnd ? 1.0F : -1.0F;
        icon.moveTo({.x = c.x - (dir * s * 0.6F), .y = c.y - s})
            .lineTo({.x = c.x + (dir * s * 0.5F), .y = c.y})
            .lineTo({.x = c.x - (dir * s * 0.6F), .y = c.y + s})
            .close();
        const float bar = c.x + (dir * s * 0.65F);
        icon.addRect(Rect{.origin = {.x = bar - (s * 0.15F), .y = c.y - s},
                          .size = {.width = s * 0.3F, .height = 2.0F * s}});
        break;
    }
    }
    painter.fillPath(icon, theme::kText);
}

coil::core::AutomationInfo IconButton::automationInfo() const {
    coil::core::AutomationInfo info;
    info.role = coil::core::AutomationRole::Button;
    info.name = std::string{nameOf(m_icon)};
    info.state.focused = m_focused;
    info.actions = {"press"};
    return info;
}

} // namespace video_editor
