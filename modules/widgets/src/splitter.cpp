#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/splitter.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

namespace coil::widgets {

namespace {

/// Whether `point` is inside `rect` (left and top edges included, right and bottom excluded).
bool contains(foundation::Rect rect, foundation::Point point) {
    return point.x >= rect.left() && point.y >= rect.top() && point.x < rect.right() &&
           point.y < rect.bottom();
}

/// `value` if it is finite and positive, else 0.
float nonNegative(float value) {
    return std::isfinite(value) && value > 0.0F ? value : 0.0F;
}

/// Measures `pane` to exactly `rect`'s size and places it there.
void place(core::Widget& pane, foundation::Rect rect) {
    const Expected<layout::BoxConstraints> tight = layout::BoxConstraints::tight(rect.size);
    COIL_EXPECTS(tight.has_value()); // the splitter's arithmetic keeps sizes finite and >= 0
    static_cast<void>(pane.measure(*tight));
    pane.arrange(rect);
}

/// `divider` widened by `margin` on each side along `axis`, kept within `content`.
foundation::Rect widened(foundation::Rect divider, float margin, SplitAxis axis,
                         foundation::Rect content) {
    if (axis == SplitAxis::Horizontal) {
        const float left = std::max(divider.left() - margin, content.left());
        const float right = std::min(divider.right() + margin, content.right());
        return foundation::Rect{
            .origin = {.x = left, .y = divider.top()},
            .size = {.width = std::max(right - left, 0.0F), .height = divider.size.height}};
    }
    const float top = std::max(divider.top() - margin, content.top());
    const float bottom = std::min(divider.bottom() + margin, content.bottom());
    return foundation::Rect{
        .origin = {.x = divider.left(), .y = top},
        .size = {.width = divider.size.width, .height = std::max(bottom - top, 0.0F)}};
}

} // namespace

std::unique_ptr<Splitter> Splitter::create(core::UiContext& context, SplitAxis axis,
                                           std::unique_ptr<core::Widget> first,
                                           std::unique_ptr<core::Widget> second,
                                           SplitterStyle style) {
    COIL_EXPECTS(first != nullptr && second != nullptr);
    COIL_EXPECTS(std::isfinite(style.thickness) && style.thickness >= 0.0F);
    COIL_EXPECTS(std::isfinite(style.grabMargin) && style.grabMargin >= 0.0F);
    auto splitter = std::make_unique<Splitter>(ConstructionKey{}, context, axis, style);
    splitter->m_first = &splitter->addChild(std::move(first));
    splitter->m_second = &splitter->addChild(std::move(second));
    return splitter;
}

Splitter::Splitter(ConstructionKey /*key*/, core::UiContext& context, SplitAxis axis,
                   SplitterStyle style)
    : Widget(context)
    , m_axis{axis}
    , m_style{style} {}

void Splitter::setFraction(float fraction) {
    const float clamped = std::isnan(fraction) ? 0.5F : std::clamp(fraction, 0.0F, 1.0F);
    if (clamped != m_fraction) {
        m_fraction = clamped;
        invalidate();
    }
}

void Splitter::setMinimums(PaneMinimums minimums) {
    m_minimums =
        PaneMinimums{.first = nonNegative(minimums.first), .second = nonNegative(minimums.second)};
    invalidate();
}

void Splitter::setOnFractionChanged(std::function<void(float)> onChanged) {
    m_onFractionChanged = std::move(onChanged);
}

core::Reply Splitter::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        if (down->button != platform::PointerButton::Primary || !contains(m_grab, down->position)) {
            return core::Reply::unhandled();
        }
        const float dividerStart =
            m_axis == SplitAxis::Horizontal ? m_divider.left() : m_divider.top();
        m_drag = Drag{.grabOffset = along(down->position) - dividerStart};
        m_hovered = true;
        invalidate();
        return core::Reply::handled().capturePointer();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        if (m_drag) {
            const float contentStart = along(contentBounds().origin);
            dragTo(along(move->position) - m_drag->grabOffset - contentStart);
            return core::Reply::handled();
        }
        const bool over = contains(m_grab, move->position);
        update(m_hovered, over);
        return over ? core::Reply::handled() : core::Reply::unhandled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent)) {
        if (up->button != platform::PointerButton::Primary || !m_drag) {
            return core::Reply::unhandled();
        }
        m_drag.reset();
        m_hovered = contains(m_grab, up->position);
        invalidate();
        return core::Reply::handled().releasePointer();
    }
    if (std::holds_alternative<core::PointerLeave>(intent)) {
        if (!m_drag) {
            update(m_hovered, false);
        }
        return core::Reply::unhandled();
    }
    return core::Reply::unhandled();
}

std::optional<platform::CursorShape> Splitter::cursor(foundation::Point position) const {
    if (!m_drag && !contains(m_grab, position)) {
        return std::nullopt;
    }
    return m_axis == SplitAxis::Horizontal ? platform::CursorShape::ResizeHorizontal
                                           : platform::CursorShape::ResizeVertical;
}

foundation::Size Splitter::measureContent(const layout::BoxConstraints& constraints) {
    const layout::BoxConstraints loose = constraints.loosen();
    const foundation::Size first = m_first->measure(loose);
    const foundation::Size second = m_second->measure(loose);
    const bool horizontal = m_axis == SplitAxis::Horizontal;
    const foundation::Size natural =
        horizontal ? foundation::Size{.width = first.width + m_style.thickness + second.width,
                                      .height = std::max(first.height, second.height)}
                   : foundation::Size{.width = std::max(first.width, second.width),
                                      .height = first.height + m_style.thickness + second.height};
    return constraints.constrain(foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : natural.width,
        .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : natural.height});
}

void Splitter::arrangeContent(foundation::Rect contentBounds) {
    const foundation::Point origin = contentBounds.origin;
    const foundation::Size size = contentBounds.size;
    if (m_axis == SplitAxis::Horizontal) {
        const float thickness = std::min(m_style.thickness, size.width);
        m_available = size.width - thickness;
        const float first = firstExtent(m_available);
        place(*m_first,
              foundation::Rect{.origin = origin, .size = {.width = first, .height = size.height}});
        m_divider = foundation::Rect{.origin = {.x = origin.x + first, .y = origin.y},
                                     .size = {.width = thickness, .height = size.height}};
        place(*m_second,
              foundation::Rect{.origin = {.x = m_divider.right(), .y = origin.y},
                               .size = {.width = m_available - first, .height = size.height}});
    } else {
        const float thickness = std::min(m_style.thickness, size.height);
        m_available = size.height - thickness;
        const float first = firstExtent(m_available);
        place(*m_first,
              foundation::Rect{.origin = origin, .size = {.width = size.width, .height = first}});
        m_divider = foundation::Rect{.origin = {.x = origin.x, .y = origin.y + first},
                                     .size = {.width = size.width, .height = thickness}};
        place(*m_second,
              foundation::Rect{.origin = {.x = origin.x, .y = m_divider.bottom()},
                               .size = {.width = size.width, .height = m_available - first}});
    }
    m_grab = widened(m_divider, m_style.grabMargin, m_axis, contentBounds);
}

bool Splitter::hitTestBeforeChildren(foundation::Point position) const {
    return contains(m_grab, position);
}

void Splitter::paint(render::Painter& painter) const {
    if (m_divider.size.width <= 0.0F || m_divider.size.height <= 0.0F) {
        return;
    }
    render::Color color = m_style.divider;
    if (m_drag) {
        color = m_style.dragging;
    } else if (m_hovered) {
        color = m_style.hovered;
    }
    painter.fillRect(m_divider, color);
}

core::AutomationInfo Splitter::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Group,
                                .value = static_cast<double>(m_fraction)};
}

float Splitter::firstExtent(float available) const noexcept {
    const float space = std::max(available, 0.0F);
    const float upper = std::max(m_minimums.first, space - m_minimums.second);
    const float wanted = std::round(m_fraction * space);
    return std::min(std::clamp(wanted, m_minimums.first, upper), space);
}

float Splitter::along(foundation::Point point) const noexcept {
    return m_axis == SplitAxis::Horizontal ? point.x : point.y;
}

void Splitter::dragTo(float start) {
    if (m_available <= 0.0F) {
        return;
    }
    const float upper = std::max(m_minimums.first, m_available - m_minimums.second);
    const float first = std::min(std::clamp(start, m_minimums.first, upper), m_available);
    changeFraction(first / m_available);
}

void Splitter::changeFraction(float fraction) {
    if (fraction == m_fraction) {
        return;
    }
    m_fraction = fraction;
    invalidate();
    if (m_onFractionChanged) {
        m_onFractionChanged(m_fraction);
    }
}

void Splitter::update(bool& flag, bool value) {
    if (flag != value) {
        flag = value;
        invalidate();
    }
}

} // namespace coil::widgets
