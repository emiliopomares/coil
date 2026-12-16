#include "shell.hpp"

#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>

#include <string>
#include <utility>

namespace material_editor {

using coil::foundation::Point;
using coil::foundation::Rect;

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
