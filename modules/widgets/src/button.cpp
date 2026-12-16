#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/pressable.hpp>

#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace coil::widgets {

Expected<std::unique_ptr<Button>> Button::create(core::UiContext& context,
                                                 const render::TextShaper& shaper,
                                                 ButtonStyle style, std::string text) {
    Expected<std::unique_ptr<Label>> label =
        Label::create(context, shaper, style.text, std::move(text));
    if (!label) {
        return std::unexpected{label.error()};
    }
    if (Expected<void> placed = (*label)->setModifiers(
            layout::ModifierChain{}.then(layout::padding(style.padding)).then(layout::center()));
        !placed) {
        return std::unexpected{placed.error()};
    }
    auto button = std::make_unique<Button>(ConstructionKey{}, context, style);
    button->m_label = &button->addChild(std::move(*label));
    return button;
}

Button::Button(ConstructionKey /*key*/, core::UiContext& context, ButtonStyle style)
    : Pressable(context)
    , m_style{style} {}

void Button::setOnClick(std::function<void()> onClick) {
    m_onClick = std::move(onClick);
}

void Button::enabledChanged() {
    Pressable::enabledChanged();
    m_label->setColor(isEnabled() ? m_style.text.color : m_style.disabledText);
}

void Button::paint(render::Painter& painter) const {
    render::Color background = m_style.normal;
    if (!isEnabled()) {
        background = m_style.disabled;
    } else if (isPressed()) {
        background = m_style.pressed;
    } else if (isHovered()) {
        background = m_style.hovered;
    }
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    painter.fillRoundedRect(contentBounds(), radii, background);
    if (isFocused() && isEnabled()) {
        painter.strokeBorder(contentBounds(), radii, m_style.focusRingWidth, m_style.focusRing);
    }
}

core::AutomationInfo Button::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Button,
                                .name = m_label->text(),
                                .state = core::AutomationState{.focused = isFocused()},
                                .actions = {"press"}};
}

void Button::clicked() {
    if (m_onClick) {
        m_onClick();
    }
}

} // namespace coil::widgets
