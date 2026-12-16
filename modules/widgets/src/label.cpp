#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <cstddef>
#include <expected>
#include <memory>
#include <string>
#include <utility>

namespace coil::widgets {

Expected<std::unique_ptr<Label>> Label::create(core::UiContext& context,
                                               const render::TextShaper& shaper, TextStyle style,
                                               std::string text) {
    Expected<render::TextLayout> lines = render::layoutText(shaper, style.font, style.size, text);
    if (!lines) {
        return std::unexpected{lines.error()};
    }
    return std::make_unique<Label>(ConstructionKey{}, context, shaper, style, std::move(text),
                                   std::move(*lines));
}

Label::Label(ConstructionKey /*key*/, core::UiContext& context, const render::TextShaper& shaper,
             TextStyle style, std::string text, render::TextLayout lines)
    : Widget(context)
    , m_shaper{&shaper}
    , m_style{style}
    , m_text{std::move(text)}
    , m_lines{std::move(lines)} {}

Expected<void> Label::setText(std::string text) {
    Expected<render::TextLayout> lines =
        render::layoutText(*m_shaper, m_style.font, m_style.size, text, m_options);
    if (!lines) {
        return std::unexpected{lines.error()};
    }
    m_text = std::move(text);
    m_lines = std::move(*lines);
    invalidate();
    return {};
}

void Label::setColor(render::Color color) {
    m_style.color = color;
    invalidate();
}

void Label::setAlignment(TextAlignment alignment) {
    m_alignment = alignment;
    invalidate();
}

void Label::setFlow(render::TextFlow flow, std::size_t maxLines) {
    m_options.flow = flow;
    m_options.maxLines = maxLines;
    breakLines(m_options.maxWidth);
    invalidate();
}

void Label::breakLines(float maxWidth) {
    m_options.maxWidth = maxWidth;
    Expected<render::TextLayout> lines =
        render::layoutText(*m_shaper, m_style.font, m_style.size, m_text, m_options);
    COIL_EXPECTS(lines.has_value()); // The same text and font were laid out before.
    m_lines = std::move(*lines);
}

foundation::Size Label::measureContent(const layout::BoxConstraints& constraints) {
    if (m_options.flow != render::TextFlow::Overflow &&
        constraints.maxWidth() != m_options.maxWidth) {
        breakLines(constraints.maxWidth());
    }
    return constraints.constrain(m_lines.size);
}

void Label::arrangeContent(foundation::Rect contentBounds) {
    if (m_options.flow != render::TextFlow::Overflow &&
        contentBounds.size.width < m_lines.size.width) {
        breakLines(contentBounds.size.width);
    }
}

void Label::paint(render::Painter& painter) const {
    float align = 0.0F;
    if (m_alignment != TextAlignment::Start) {
        align = m_alignment == TextAlignment::Center ? 0.5F : 1.0F;
    }
    foundation::Rect area = contentBounds();
    area.origin.y += (area.size.height - m_lines.size.height) / 2.0F;
    render::drawText(painter, area, m_lines, m_style.color, align);
}

core::AutomationInfo Label::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Label, .name = m_text};
}

} // namespace coil::widgets
