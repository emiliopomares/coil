#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/breadcrumbs.hpp>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

using foundation::Expected;
using foundation::Point;
using foundation::Rect;
using foundation::Size;

namespace {

bool contains(Rect rect, Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() && point.x < rect.right() &&
           point.y < rect.bottom();
}

} // namespace

Expected<std::unique_ptr<Breadcrumbs>> Breadcrumbs::create(core::UiContext& context,
                                                           const render::TextShaper& shaper,
                                                           const BreadcrumbsStyle& style,
                                                           std::vector<std::string> parts) {
    auto crumbs = std::make_unique<Breadcrumbs>(ConstructionKey{}, context, shaper, style);
    Expected<render::MeasuredText> rest =
        render::measureText(shaper, style.text.font, style.text.size, "…");
    if (!rest) {
        return std::unexpected{rest.error()};
    }
    crumbs->m_rest = std::move(*rest);
    if (Expected<void> shown = crumbs->setParts(std::move(parts)); !shown) {
        return std::unexpected{shown.error()};
    }
    return crumbs;
}

Breadcrumbs::Breadcrumbs(ConstructionKey /*key*/, core::UiContext& context,
                         const render::TextShaper& shaper, const BreadcrumbsStyle& style)
    : Widget(context)
    , m_shaper{&shaper}
    , m_style{style} {
    setFocusable(true);
}

Expected<void> Breadcrumbs::setParts(std::vector<std::string> parts) {
    std::vector<render::MeasuredText> texts;
    for (const std::string& part : parts) {
        Expected<render::MeasuredText> text =
            render::measureText(*m_shaper, m_style.text.font, m_style.text.size, part);
        if (!text) {
            return std::unexpected{text.error()};
        }
        texts.push_back(std::move(*text));
    }
    m_parts = std::move(parts);
    m_texts = std::move(texts);
    m_places.clear(); // Until the next layout there is nothing to press.
    m_restPlace.reset();
    m_hovered.reset();
    m_pressed.reset();
    m_marked = m_parts.empty() ? 0 : m_parts.size() - 1;
    invalidate();
    return {};
}

float Breadcrumbs::widthOf(const render::MeasuredText& text) const {
    return text.size.width + (2.0F * m_style.padding);
}

Size Breadcrumbs::measureContent(const layout::BoxConstraints& constraints) {
    float width = 0.0F;
    for (const render::MeasuredText& text : m_texts) {
        width += widthOf(text) + (width > 0.0F ? m_style.arrowRoom : 0.0F);
    }
    return constraints.constrain(Size{.width = width, .height = m_style.height});
}

void Breadcrumbs::arrangeContent(Rect area) {
    // From the last part outwards, as many as fit with the "…" of those that do not.
    m_first = m_texts.size();
    float width = 0.0F;
    while (m_first > 0) {
        const float more = widthOf(m_texts.at(m_first - 1)) +
                           (m_first < m_texts.size() ? m_style.arrowRoom : 0.0F);
        const float rest = m_first > 1 ? widthOf(m_rest) + m_style.arrowRoom : 0.0F;
        if (m_first < m_texts.size() && width + more + rest > area.size.width) {
            break;
        }
        width += more;
        --m_first;
    }
    float left = area.left();
    const auto next = [&](const render::MeasuredText& text) {
        const Rect place{
            .origin = {.x = left, .y = area.top()},
            .size = {.width = std::min(widthOf(text), std::max(area.right() - left, 0.0F)),
                     .height = area.size.height}};
        left = place.right() + m_style.arrowRoom;
        return place;
    };
    m_restPlace = m_first > 0 ? std::optional{next(m_rest)} : std::nullopt;
    m_places.clear();
    for (std::size_t part = m_first; part < m_texts.size(); ++part) {
        m_places.push_back(next(m_texts.at(part)));
    }
}

std::optional<Rect> Breadcrumbs::partBounds(std::size_t index) const {
    if (index < m_first || index - m_first >= m_places.size()) {
        return std::nullopt;
    }
    return m_places.at(index - m_first);
}

std::optional<Rect> Breadcrumbs::restBounds() const {
    return m_restPlace;
}

std::optional<std::size_t> Breadcrumbs::partAt(Point position) const {
    if (m_restPlace && contains(*m_restPlace, position)) {
        return m_first - 1;
    }
    for (std::size_t i = 0; i < m_places.size(); ++i) {
        if (contains(m_places.at(i), position)) {
            return m_first + i;
        }
    }
    return std::nullopt;
}

void Breadcrumbs::setHovered(std::optional<std::size_t> part) {
    if (part != m_hovered) {
        m_hovered = part;
        invalidate();
    }
}

void Breadcrumbs::choose(std::size_t part) const {
    if (part + 1 < m_parts.size() && m_onSelect) {
        m_onSelect(part);
    }
}

core::Reply Breadcrumbs::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::FocusGained>(intent) ||
        std::holds_alternative<core::FocusLost>(intent)) {
        m_focused = std::holds_alternative<core::FocusGained>(intent);
        invalidate();
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::PointerLeave>(intent)) {
        setHovered(std::nullopt);
        return core::Reply::handled();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        setHovered(partAt(move->position));
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent);
        down != nullptr && down->button == platform::PointerButton::Primary) {
        m_pressed = partAt(down->position);
        return core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && up->button == platform::PointerButton::Primary) {
        const std::optional<std::size_t> pressed = std::exchange(m_pressed, std::nullopt);
        if (pressed && pressed == partAt(up->position)) {
            choose(*pressed);
        }
        return core::Reply::handled().releasePointer();
    }
    return onKey(intent);
}

core::Reply Breadcrumbs::onKey(const core::Intent& intent) {
    if (std::holds_alternative<core::Activate>(intent)) {
        choose(m_marked);
        return core::Reply::handled();
    }
    const auto* const navigate = std::get_if<core::Navigate>(&intent);
    if (navigate == nullptr) {
        return core::Reply::unhandled();
    }
    // The innermost of the parts that gave way is on the "…".
    const std::size_t least = m_first > 0 ? m_first - 1 : 0;
    if (navigate->direction == core::NavigationDirection::Left && m_marked > least) {
        --m_marked;
    } else if (navigate->direction == core::NavigationDirection::Right &&
               m_marked + 1 < m_parts.size()) {
        ++m_marked;
    } else {
        return core::Reply::unhandled();
    }
    invalidate();
    return core::Reply::handled();
}

void Breadcrumbs::paint(render::Painter& painter) const {
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    const auto paintPart = [&](std::size_t part, const render::MeasuredText& text, Rect place) {
        const bool isLast = part + 1 == m_parts.size();
        if (m_hovered == part && !isLast) {
            painter.fillRoundedRect(place, radii, m_style.hoveredPart);
        }
        if (m_focused && m_marked == part) {
            painter.strokeBorder(place, radii, 1.0F, m_style.focusRing);
        }
        const float top = place.top() + ((place.size.height - text.size.height) / 2.0F);
        painter.pushClip(place);
        painter.drawGlyphRun({.x = place.left() + m_style.padding, .y = top + text.baseline},
                             text.run, isLast ? m_style.current : m_style.text.color);
        painter.popClip();
        if (!isLast) {
            constexpr float kHalf = 3.0F;
            const Point at{.x = place.right() + (m_style.arrowRoom / 2.0F),
                           .y = place.top() + (place.size.height / 2.0F)};
            render::Path arrow;
            arrow.moveTo({.x = at.x - (kHalf / 2.0F), .y = at.y - kHalf})
                .lineTo({.x = at.x + (kHalf / 2.0F), .y = at.y})
                .lineTo({.x = at.x - (kHalf / 2.0F), .y = at.y + kHalf});
            painter.strokePath(arrow, {.width = 1.0F}, m_style.arrow);
        }
    };
    if (m_restPlace) {
        paintPart(m_first - 1, m_rest, *m_restPlace);
    }
    for (std::size_t i = 0; i < m_places.size(); ++i) {
        paintPart(m_first + i, m_texts.at(m_first + i), m_places.at(i));
    }
}

core::AutomationInfo Breadcrumbs::automationInfo() const {
    std::string way;
    for (const std::string& part : m_parts) {
        way += (way.empty() ? "" : "/") + part;
    }
    return core::AutomationInfo{.role = core::AutomationRole::List,
                                .name = std::move(way),
                                .state = {.enabled = isEnabled(), .focused = m_focused},
                                .actions = {}};
}

} // namespace coil::widgets
