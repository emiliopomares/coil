#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/tooltip_layer.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace coil::widgets {

using foundation::Point;
using foundation::Rect;
using foundation::Size;

TooltipLayer::TooltipLayer(core::UiContext& context, const render::TextShaper& shaper,
                           const platform::Clock& clock, TooltipStyle style)
    : Widget(context)
    , m_shaper{&shaper}
    , m_clock{&clock}
    , m_style{style} {}

void TooltipLayer::follow(const core::IntentRouter& router) {
    std::optional<core::HoveredTooltip> next = router.tooltip();
    if (next && m_target && next->widget == m_target->widget && next->text == m_target->text) {
        if (!m_shown) {
            m_target->position = next->position; // It shows where the pointer came to rest.
        }
        return;
    }
    if (!next && !m_target) {
        return;
    }
    if (next) {
        auto lines =
            render::layoutText(*m_shaper, m_style.text.font, m_style.text.size, next->text,
                               {.flow = render::TextFlow::Wrap, .maxWidth = m_style.maxTextWidth});
        if (lines) {
            m_lines = std::move(*lines);
        } else {
            next.reset(); // Text that cannot be drawn gets no tooltip.
        }
    }
    const bool wasShown = m_shown;
    m_target = std::move(next);
    m_shown = false;
    if (m_target) {
        const platform::Clock::Duration delay =
            wasShown ? platform::Clock::Duration::zero() : m_style.delay;
        m_showAt = m_clock->now() + delay;
        if (platform::FrameScheduler* const frames = context().frameScheduler()) {
            frames->requestFrameAfter(delay);
        }
    }
    if (wasShown) {
        invalidate();
    }
}

std::string TooltipLayer::shownText() const {
    return m_shown && m_target ? m_target->text : std::string{};
}

std::optional<Rect> TooltipLayer::boxBounds() const {
    if (!m_shown || !m_target) {
        return std::nullopt;
    }
    const Rect area = bounds();
    const Size size{.width = m_lines.size.width + m_style.padding.left + m_style.padding.right,
                    .height = m_lines.size.height + m_style.padding.top + m_style.padding.bottom};
    const Point at = fromRoot(m_target->position);
    // Below the pointer, or above it where there is no room; never past the left edge.
    const float left =
        std::max(std::min(at.x + m_style.distance.x, area.right() - size.width), area.left());
    const float below = at.y + m_style.distance.y;
    const float top = below + size.height <= area.bottom()
                          ? below
                          : std::max(at.y - size.height - m_style.padding.top, area.top());
    return Rect{.origin = {.x = left, .y = top}, .size = size};
}

void TooltipLayer::arrangeContent(Rect /*contentBounds*/) {
    m_shown = m_target.has_value() && m_clock->now() >= m_showAt;
}

void TooltipLayer::paint(render::Painter& painter) const {
    const std::optional<Rect> box = boxBounds();
    if (!box) {
        return;
    }
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    painter.drawShadow(*box, radii, m_style.shadow);
    painter.fillRoundedRect(*box, radii, m_style.background);
    painter.strokeBorder(*box, radii, 1.0F, m_style.border);
    render::drawText(painter,
                     Rect{.origin = {.x = box->left() + m_style.padding.left,
                                     .y = box->top() + m_style.padding.top},
                          .size = m_lines.size},
                     m_lines, m_style.text.color);
}

bool TooltipLayer::hitTest(Point /*position*/) const {
    return false;
}

core::AutomationInfo TooltipLayer::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::Label, .name = shownText(), .state = {}, .actions = {}};
}

} // namespace coil::widgets
