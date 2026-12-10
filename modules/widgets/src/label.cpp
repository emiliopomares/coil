#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <expected>
#include <memory>
#include <string>
#include <utility>

namespace coil::widgets {

Expected<std::unique_ptr<Label>> Label::create(core::UiContext& context,
                                               const render::TextShaper& shaper, TextStyle style,
                                               std::string text) {
    Expected<render::MeasuredText> measured =
        render::measureText(shaper, style.font, style.size, text);
    if (!measured) {
        return std::unexpected{measured.error()};
    }
    return std::make_unique<Label>(ConstructionKey{}, context, shaper, style, std::move(text),
                                   std::move(*measured));
}

Label::Label(ConstructionKey /*key*/, core::UiContext& context, const render::TextShaper& shaper,
             TextStyle style, std::string text, render::MeasuredText measured)
    : Widget(context)
    , m_shaper{&shaper}
    , m_style{style}
    , m_text{std::move(text)}
    , m_measured{std::move(measured)} {}

Expected<void> Label::setText(std::string text) {
    Expected<render::MeasuredText> measured =
        render::measureText(*m_shaper, m_style.font, m_style.size, text);
    if (!measured) {
        return std::unexpected{measured.error()};
    }
    m_text = std::move(text);
    m_measured = std::move(*measured);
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

foundation::Size Label::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(m_measured.size);
}

void Label::paint(render::Painter& painter) const {
    const foundation::Rect content = contentBounds();
    const float slack = content.size.width - m_measured.size.width;
    float left = content.origin.x;
    if (m_alignment == TextAlignment::Center) {
        left += slack / 2.0F;
    } else if (m_alignment == TextAlignment::End) {
        left += slack;
    }
    const float top = content.origin.y + ((content.size.height - m_measured.size.height) / 2.0F);
    painter.drawGlyphRun(foundation::Point{.x = left, .y = top + m_measured.baseline},
                         m_measured.run, m_style.color);
}

core::AutomationInfo Label::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Label, .name = m_text};
}

} // namespace coil::widgets
