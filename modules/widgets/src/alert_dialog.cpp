#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/alert_dialog.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/label.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

[[nodiscard]] bool validLength(float value) noexcept {
    return std::isfinite(value) && value >= 0.0F;
}

/// Measures `widget` at its natural size within `room` and arranges it at `origin`.
void placeAt(core::Widget& widget, foundation::Point origin, foundation::Size size) {
    const Expected<layout::BoxConstraints> tight = layout::BoxConstraints::tight(size);
    COIL_EXPECTS(tight.has_value()); // sizes come from measure(), so are finite and >= 0
    static_cast<void>(widget.measure(*tight));
    widget.arrange(foundation::Rect{.origin = origin, .size = size});
}

/// Whether an intent comes from a pointer: the dialog swallows these so nothing behind it gets
/// them.
[[nodiscard]] bool isPointerIntent(const core::Intent& intent) noexcept {
    return std::holds_alternative<core::PointerDown>(intent) ||
           std::holds_alternative<core::PointerUp>(intent) ||
           std::holds_alternative<core::PointerMove>(intent) ||
           std::holds_alternative<core::Scroll>(intent);
}

} // namespace

Expected<std::unique_ptr<AlertDialog>>
AlertDialog::create(core::UiContext& context, const render::TextShaper& shaper,
                    AlertDialogStyle style, std::string title, std::string message,
                    const std::vector<std::string>& buttons) {
    COIL_EXPECTS(!buttons.empty());
    COIL_EXPECTS(validLength(style.borderWidth) && validLength(style.cornerRadius) &&
                 validLength(style.padding) && validLength(style.spacing) &&
                 validLength(style.minPanelWidth) && validLength(style.maxMessageWidth) &&
                 validLength(style.margin));
    Expected<std::unique_ptr<Label>> titleLabel =
        Label::create(context, shaper, style.title, std::move(title));
    if (!titleLabel) {
        return std::unexpected{titleLabel.error()};
    }
    Expected<std::unique_ptr<Label>> messageLabel =
        Label::create(context, shaper, style.message, std::move(message));
    if (!messageLabel) {
        return std::unexpected{messageLabel.error()};
    }
    auto dialog = std::make_unique<AlertDialog>(ConstructionKey{}, context, style);
    dialog->m_title = &dialog->addChild(std::move(*titleLabel));
    dialog->m_message = &dialog->addChild(std::move(*messageLabel));
    dialog->m_message->setFlow(render::TextFlow::Wrap);
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        Expected<std::unique_ptr<Button>> button =
            Button::create(context, shaper, style.button, buttons.at(index));
        if (!button) {
            return std::unexpected{button.error()};
        }
        Button& added = dialog->addChild(std::move(*button));
        added.setOnClick([raw = dialog.get(), index] { raw->dismiss(index); });
        dialog->m_buttons.push_back(&added);
    }
    return dialog;
}

AlertDialog::AlertDialog(ConstructionKey /*key*/, core::UiContext& context, AlertDialogStyle style)
    : Widget(context)
    , m_style{style} {}

void AlertDialog::setOnDismiss(std::function<void()> onDismiss) {
    m_onDismiss = std::move(onDismiss);
}

core::Reply AlertDialog::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::Cancel>(intent)) {
        dismiss(std::nullopt);
        return core::Reply::handled();
    }
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        return moveFocus(*navigate);
    }
    // Pointer input stops here.
    if (isPointerIntent(intent)) {
        return core::Reply::handled();
    }
    return core::Reply::unhandled();
}

core::Reply AlertDialog::moveFocus(const core::Navigate& navigate) const {
    const bool back = navigate.direction == core::NavigationDirection::Previous ||
                      navigate.direction == core::NavigationDirection::Left ||
                      navigate.direction == core::NavigationDirection::Up;
    const std::size_t count = m_buttons.size();
    const auto focused =
        std::ranges::find_if(m_buttons, [](const Button* button) { return button->isFocused(); });
    // Nothing focused: the default button, whichever way.
    std::size_t index = count - 1;
    if (focused != m_buttons.end()) {
        const auto at = static_cast<std::size_t>(std::distance(m_buttons.begin(), focused));
        index = (at + (back ? count - 1 : 1)) % count;
    }
    return core::Reply::handled().focus(m_buttons.at(index)->handle());
}

foundation::Size AlertDialog::buttonRow() const {
    foundation::Size row{.width = m_style.spacing * static_cast<float>(m_buttons.size() - 1)};
    for (const Button* const button : m_buttons) {
        row.width += button->measuredSize().width;
        row.height = std::max(row.height, button->measuredSize().height);
    }
    return row;
}

foundation::Size AlertDialog::measureContent(const layout::BoxConstraints& constraints) {
    const foundation::Size natural = panelSize(constraints.maxWidth() - (2.0F * m_style.margin));
    return constraints.constrain(foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : natural.width,
        .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : natural.height});
}

foundation::Size AlertDialog::panelSize(float maxWidth) {
    const layout::BoxConstraints loose = layout::BoxConstraints::unbounded();
    const foundation::Size title = m_title->measure(loose);
    const float messageRoom =
        std::clamp(maxWidth - (2.0F * m_style.padding), 0.0F, m_style.maxMessageWidth);
    const foundation::Size message = m_message->measure(
        layout::BoxConstraints::create(0.0F, messageRoom, 0.0F, layout::kUnbounded)
            .value_or(loose));
    for (Button* const each : m_buttons) {
        static_cast<void>(each->measure(loose));
    }
    const foundation::Size button = buttonRow();
    const float inner = std::max({title.width, message.width, button.width});
    return foundation::Size{.width =
                                std::max(inner + (2.0F * m_style.padding), m_style.minPanelWidth),
                            .height = title.height + message.height + button.height +
                                      (2.0F * m_style.spacing) + (2.0F * m_style.padding)};
}

void AlertDialog::arrangeContent(foundation::Rect contentBounds) {
    const float roomWidth = std::max(contentBounds.size.width - (2.0F * m_style.margin), 0.0F);
    const foundation::Size natural = panelSize(roomWidth);
    const float roomHeight = std::max(contentBounds.size.height - (2.0F * m_style.margin), 0.0F);
    const foundation::Size panel{.width = std::min(natural.width, roomWidth),
                                 .height = std::min(natural.height, roomHeight)};
    m_panel = foundation::Rect{
        .origin = {.x = contentBounds.left() + ((contentBounds.size.width - panel.width) / 2.0F),
                   .y = contentBounds.top() + ((contentBounds.size.height - panel.height) / 2.0F)},
        .size = panel};

    // Children keep their natural heights; widths are limited to the panel's inside (labels clip).
    const float left = m_panel.left() + m_style.padding;
    const float innerWidth = std::max(panel.width - (2.0F * m_style.padding), 0.0F);
    const auto fit = [innerWidth](foundation::Size size) {
        return foundation::Size{.width = std::min(size.width, innerWidth), .height = size.height};
    };
    float top = m_panel.top() + m_style.padding;
    const foundation::Size title = fit(m_title->measuredSize());
    placeAt(*m_title, {.x = left, .y = top}, title);
    top += title.height + m_style.spacing;
    const foundation::Size message = fit(m_message->measuredSize());
    placeAt(*m_message, {.x = left, .y = top}, message);
    top += message.height + m_style.spacing;
    float x = left + std::max(innerWidth - buttonRow().width, 0.0F);
    for (Button* const each : m_buttons) {
        const foundation::Size button = fit(each->measuredSize());
        placeAt(*each, {.x = x, .y = top}, button);
        x += button.width + m_style.spacing;
    }
}

void AlertDialog::paint(render::Painter& painter) const {
    painter.fillRect(bounds(), m_style.scrim);
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    painter.drawShadow(m_panel, radii, m_style.shadow);
    painter.fillRoundedRect(m_panel, radii, m_style.panel);
    painter.strokeBorder(m_panel, radii, m_style.borderWidth, m_style.border);
}

core::AutomationInfo AlertDialog::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Panel,
                                .name = m_title->text(),
                                .state = core::AutomationState{.enabled = !m_dismissed},
                                .actions = {}};
}

void AlertDialog::dismiss(std::optional<std::size_t> choice) {
    if (m_dismissed) {
        return;
    }
    m_dismissed = true;
    m_choice = choice;
    for (Button* const button : m_buttons) {
        button->setEnabled(false);
    }
    if (m_onDismiss) {
        m_onDismiss();
    }
}

} // namespace coil::widgets
