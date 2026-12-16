#include "shell.hpp"

#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <string>
#include <utility>

namespace material_editor {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;

Size Rows::measureContent(const coil::layout::BoxConstraints& constraints) {
    return constraints.constrain(
        Size{.width = constraints.hasBoundedWidth() ? constraints.maxWidth() : 800.0F,
             .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : 600.0F});
}

void Rows::arrangeContent(Rect content) {
    const float fixed = std::accumulate(m_heights.begin(), m_heights.end(), 0.0F);
    const float rest = std::max(content.size.height - fixed, 0.0F);
    float top = content.top();
    for (std::size_t index = 0; index < childCount(); ++index) {
        const float height = m_heights.at(index) > 0.0F ? m_heights.at(index) : rest;
        const Rect slot{.origin = {.x = content.left(), .y = top},
                        .size = {.width = content.size.width, .height = height}};
        coil::core::Widget& child = childAt(index);
        static_cast<void>(child.measure(coil::layout::BoxConstraints::tight(slot.size).value_or(
            coil::layout::BoxConstraints{})));
        child.arrange(slot);
        top += height;
    }
}

StatusBar::StatusBar(coil::core::UiContext& context, const TextCache& text)
    : Widget(context)
    , m_text(&text) {}

void StatusBar::setMessage(std::string message) {
    if (message != m_message) {
        m_message = std::move(message);
        invalidate();
    }
}

void StatusBar::setInfo(std::string info) {
    if (info != m_info) {
        m_info = std::move(info);
        invalidate();
    }
}

void StatusBar::paint(coil::render::Painter& painter) const {
    constexpr float kMargin = 12.0F;
    const Rect area = contentBounds();
    painter.fillRect(bounds(), theme::kStatusBar);
    const auto draw = [&](const std::string& text, bool right) {
        if (const coil::render::MeasuredText* line = text.empty() ? nullptr : m_text->text(text)) {
            const float top = area.top() + ((area.size.height - line->size.height) / 2.0F);
            const float left =
                right ? area.right() - kMargin - line->size.width : area.left() + kMargin;
            painter.drawGlyphRun(Point{.x = left, .y = top + line->baseline}, line->run,
                                 right ? theme::kDimText : theme::kLabel);
        }
    };
    draw(m_message, false);
    draw(m_info, true);
}

coil::core::AutomationInfo StatusBar::automationInfo() const {
    return coil::core::AutomationInfo{
        .role = coil::core::AutomationRole::Label, .name = m_message, .state = {}, .actions = {}};
}

} // namespace material_editor
