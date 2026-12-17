#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/actions.hpp>
#include <coil/widgets/image_view.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/pressable.hpp>
#include <coil/widgets/toolbar.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace coil::widgets {

using foundation::Rect;
using foundation::Size;

ToolButton::ToolButton(core::UiContext& context, std::string name, ToolButtonStyle style)
    : Pressable(context)
    , m_name{std::move(name)}
    , m_style{style} {}

void ToolButton::setPicture(Picture picture) {
    m_picture = picture;
    invalidate();
}

void ToolButton::setChecked(bool checked) {
    if (checked != m_checked) {
        m_checked = checked;
        invalidate();
    }
}

void ToolButton::setOnClick(std::function<void()> onClick) {
    m_onClick = std::move(onClick);
}

void ToolButton::clicked() {
    if (m_onClick) {
        m_onClick();
    }
}

Size ToolButton::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(Size{.width = m_style.size, .height = m_style.size});
}

void ToolButton::paint(render::Painter& painter) const {
    const Rect box = contentBounds();
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    if (m_checked) {
        painter.fillRoundedRect(box, radii, m_style.checked);
    }
    if (isEnabled() && (isPressed() || isHovered())) {
        painter.fillRoundedRect(box, radii, isPressed() ? m_style.pressed : m_style.hovered);
    }
    const float side = m_style.iconSize;
    render::SurfaceView view{.tint = m_style.tint};
    view.tint.a *= isEnabled() ? 1.0F : m_style.disabledOpacity;
    drawPicture(painter, m_picture,
                Rect{.origin = {.x = box.left() + ((box.size.width - side) / 2.0F),
                                .y = box.top() + ((box.size.height - side) / 2.0F)},
                     .size = {.width = side, .height = side}},
                ImageFit::Contain, view);
    if (isFocused() && isEnabled()) {
        painter.strokeBorder(box, radii, 1.0F, m_style.focusRing);
    }
}

core::AutomationInfo ToolButton::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Button,
                                .name = m_name,
                                .state = core::AutomationState{.enabled = isEnabled(),
                                                               .focused = isFocused(),
                                                               .checked = m_checked},
                                .actions = {"press"}};
}

Toolbar::Toolbar(core::UiContext& context, const ActionSet& actions, ToolbarStyle style)
    : LinearPanel(context, layout::Axis::Horizontal,
                  {.spacing = style.spacing, .crossAxis = layout::CrossAxisAlignment::Center},
                  style.panel)
    , m_actions{&actions}
    , m_style{style} {}

Size Toolbar::measureContent(const layout::BoxConstraints& constraints) {
    const float edges = 2.0F * m_style.padding;
    const Size buttons =
        LinearPanel::measureContent(constraints.deflate({.left = m_style.padding,
                                                         .top = m_style.padding,
                                                         .right = m_style.padding,
                                                         .bottom = m_style.padding}));
    return constraints.constrain(
        Size{.width = buttons.width + edges, .height = buttons.height + edges});
}

void Toolbar::arrangeContent(Rect contentBounds) {
    const float pad = m_style.padding;
    LinearPanel::arrangeContent(
        Rect{.origin = {.x = contentBounds.left() + pad, .y = contentBounds.top() + pad},
             .size = {.width = std::max(contentBounds.size.width - (2.0F * pad), 0.0F),
                      .height = std::max(contentBounds.size.height - (2.0F * pad), 0.0F)}});
}

ToolButton& Toolbar::addAction(platform::MenuCommand id, Picture picture) {
    const Action* const action = m_actions->find(id);
    COIL_EXPECTS(action != nullptr);
    ToolButton& button =
        addChild(std::make_unique<ToolButton>(context(), action->label, m_style.button));
    button.setFocusable(false);
    button.setTooltip(m_actions->hint(id));
    button.setPicture(picture);
    button.setOnClick([actions = m_actions, id] { static_cast<void>(actions->run(id)); });
    m_buttons.emplace_back(id, &button);
    refresh();
    return button;
}

void Toolbar::addSeparator() {
    Panel& line = addChild(std::make_unique<Panel>(
        context(), PanelStyle{.background = m_style.separator, .border = {}}));
    const bool sized =
        line.setModifiers(
                layout::ModifierChain{}
                    .then(layout::padding({.left = m_style.spacing, .right = m_style.spacing}))
                    .then(layout::size({.width = 1.0F, .height = m_style.button.iconSize})))
            .has_value();
    COIL_EXPECTS(sized);
}

ToolButton* Toolbar::button(platform::MenuCommand id) const {
    const auto found =
        std::ranges::find(m_buttons, id, &std::pair<platform::MenuCommand, ToolButton*>::first);
    return found != m_buttons.end() ? found->second : nullptr;
}

void Toolbar::refresh() {
    for (const auto& [id, button] : m_buttons) {
        button->setEnabled(m_actions->isEnabled(id));
        button->setChecked(m_actions->isChecked(id));
    }
}

} // namespace coil::widgets
