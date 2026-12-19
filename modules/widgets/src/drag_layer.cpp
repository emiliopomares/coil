#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/drag_layer.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace coil::widgets {

using foundation::Point;
using foundation::Rect;
using foundation::Size;

DragLayer::DragLayer(core::UiContext& context, const render::TextShaper& shaper,
                     DragLayerStyle style)
    : Widget(context)
    , m_shaper{&shaper}
    , m_style{style} {}

void DragLayer::follow(const core::IntentRouter& router) {
    std::optional<Shown> next;
    if (const std::optional<core::ActiveDrag>& drag = router.drag();
        drag && !drag->payload.label().empty()) {
        next = Shown{.label = drag->payload.label(),
                     .position = drag->position,
                     .accepted = !drag->target.isNull()};
    }
    if (next == m_shown) {
        return;
    }
    if (next && (!m_shown || next->label != m_shown->label)) {
        // A label that cannot be drawn leaves an empty box.
        m_lines = render::layoutText(
                      *m_shaper, m_style.text.font, m_style.text.size, next->label,
                      {.flow = render::TextFlow::Ellipsis, .maxWidth = m_style.maxTextWidth})
                      .value_or(render::TextLayout{});
    }
    m_shown = std::move(next);
    invalidate();
}

std::optional<Rect> DragLayer::boxBounds() const {
    if (!m_shown) {
        return std::nullopt;
    }
    const Rect area = bounds();
    const Size size{.width = m_lines.size.width + m_style.padding.left + m_style.padding.right,
                    .height = m_lines.size.height + m_style.padding.top + m_style.padding.bottom};
    const Point at = fromRoot(m_shown->position);
    return Rect{
        .origin = {.x = std::max(std::min(at.x + m_style.distance.x, area.right() - size.width),
                                 area.left()),
                   .y = std::max(std::min(at.y + m_style.distance.y, area.bottom() - size.height),
                                 area.top())},
        .size = size};
}

void DragLayer::paint(render::Painter& painter) const {
    const std::optional<Rect> box = boxBounds();
    if (!box || !m_shown) {
        return;
    }
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    painter.drawShadow(*box, radii, m_style.shadow);
    painter.fillRoundedRect(*box, radii, m_style.background);
    painter.strokeBorder(*box, radii, 1.0F,
                         m_shown->accepted ? m_style.acceptedBorder : m_style.border);
    render::drawText(painter,
                     Rect{.origin = {.x = box->left() + m_style.padding.left,
                                     .y = box->top() + m_style.padding.top},
                          .size = m_lines.size},
                     m_lines, m_style.text.color);
}

bool DragLayer::hitTest(Point /*position*/) const {
    return false;
}

core::AutomationInfo DragLayer::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Label,
                                .name = m_shown ? m_shown->label : std::string{},
                                .state = {},
                                .actions = {}};
}

} // namespace coil::widgets
