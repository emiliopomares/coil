#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/label.hpp>

#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

/// Whether `point` is inside `rect` (left and top edges included, right and bottom excluded).
bool contains(foundation::Rect rect, foundation::Point point) {
    return point.x >= rect.left() && point.y >= rect.top() &&
           point.x < rect.left() + rect.size.width && point.y < rect.top() + rect.size.height;
}

} // namespace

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
    : Widget(context)
    , m_style{style} {
    setFocusable(true);
}

void Button::setOnClick(std::function<void()> onClick) {
    m_onClick = std::move(onClick);
}

void Button::setEnabled(bool enabled) {
    if (enabled == m_enabled) {
        return;
    }
    m_enabled = enabled;
    m_pressed = m_pressed && enabled;
    setFocusable(enabled);
    m_label->setColor(enabled ? m_style.text.color : m_style.disabledText);
    invalidate();
}

core::Reply Button::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    // Hover and focus are tracked even while disabled, so the look is right when re-enabled.
    if (std::holds_alternative<core::PointerEnter>(intent)) {
        update(m_hovered, true);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::PointerLeave>(intent)) {
        update(m_hovered, false);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusGained>(intent)) {
        update(m_focused, true);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusLost>(intent)) {
        update(m_focused, false);
        return core::Reply::handled();
    }
    if (!m_enabled) {
        return core::Reply::unhandled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        if (down->button != platform::PointerButton::Primary) {
            return core::Reply::unhandled();
        }
        update(m_pressed, true);
        return core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent)) {
        if (up->button != platform::PointerButton::Primary || !m_pressed) {
            return core::Reply::unhandled();
        }
        update(m_pressed, false);
        if (contains(contentBounds(), up->position)) {
            click();
        }
        return core::Reply::handled().releasePointer();
    }
    if (std::holds_alternative<core::Activate>(intent)) {
        click();
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::Cancel>(intent) && m_pressed) {
        update(m_pressed, false);
        return core::Reply::handled();
    }
    return core::Reply::unhandled();
}

void Button::paint(render::Painter& painter) const {
    render::Color background = m_style.normal;
    if (!m_enabled) {
        background = m_style.disabled;
    } else if (m_pressed) {
        background = m_style.pressed;
    } else if (m_hovered) {
        background = m_style.hovered;
    }
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    painter.fillRoundedRect(contentBounds(), radii, background);
    if (m_focused && m_enabled) {
        painter.strokeBorder(contentBounds(), radii, m_style.focusRingWidth, m_style.focusRing);
    }
}

core::AutomationInfo Button::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::Button,
        .name = m_label->text(),
        .state = core::AutomationState{.enabled = m_enabled, .focused = m_focused},
        .actions = m_enabled ? std::vector<std::string>{"press"} : std::vector<std::string>{}};
}

void Button::click() const {
    if (m_onClick) {
        m_onClick();
    }
}

void Button::update(bool& flag, bool value) {
    if (flag != value) {
        flag = value;
        invalidate();
    }
}

} // namespace coil::widgets
