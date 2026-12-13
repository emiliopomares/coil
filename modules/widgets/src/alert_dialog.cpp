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
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/alert_dialog.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/label.hpp>

#include <algorithm>
#include <cmath>
#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <variant>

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

Expected<std::unique_ptr<AlertDialog>> AlertDialog::create(core::UiContext& context,
                                                           const render::TextShaper& shaper,
                                                           AlertDialogStyle style,
                                                           std::string title, std::string message) {
    COIL_EXPECTS(validLength(style.borderWidth) && validLength(style.cornerRadius) &&
                 validLength(style.padding) && validLength(style.spacing) &&
                 validLength(style.minPanelWidth) && validLength(style.margin));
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
    Expected<std::unique_ptr<Button>> ok = Button::create(context, shaper, style.button, "OK");
    if (!ok) {
        return std::unexpected{ok.error()};
    }
    auto dialog = std::make_unique<AlertDialog>(ConstructionKey{}, context, style);
    dialog->m_title = &dialog->addChild(std::move(*titleLabel));
    dialog->m_message = &dialog->addChild(std::move(*messageLabel));
    dialog->m_ok = &dialog->addChild(std::move(*ok));
    dialog->m_ok->setOnClick([raw = dialog.get()] { raw->dismiss(); });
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
        dismiss();
        return core::Reply::handled();
    }
    // Pointer input stops here, and so does navigation: unhandled, it would move focus out.
    if (isPointerIntent(intent) || std::holds_alternative<core::Navigate>(intent)) {
        return core::Reply::handled();
    }
    return core::Reply::unhandled();
}

foundation::Size AlertDialog::measureContent(const layout::BoxConstraints& constraints) {
    const foundation::Size natural = panelSize();
    return constraints.constrain(foundation::Size{
        .width = constraints.hasBoundedWidth() ? constraints.maxWidth() : natural.width,
        .height = constraints.hasBoundedHeight() ? constraints.maxHeight() : natural.height});
}

foundation::Size AlertDialog::panelSize() {
    const layout::BoxConstraints loose = layout::BoxConstraints::unbounded();
    const foundation::Size title = m_title->measure(loose);
    const foundation::Size message = m_message->measure(loose);
    const foundation::Size button = m_ok->measure(loose);
    const float inner = std::max({title.width, message.width, button.width});
    return foundation::Size{.width =
                                std::max(inner + (2.0F * m_style.padding), m_style.minPanelWidth),
                            .height = title.height + message.height + button.height +
                                      (2.0F * m_style.spacing) + (2.0F * m_style.padding)};
}

void AlertDialog::arrangeContent(foundation::Rect contentBounds) {
    const foundation::Size natural = panelSize();
    const float roomWidth = std::max(contentBounds.size.width - (2.0F * m_style.margin), 0.0F);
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
    const foundation::Size button = fit(m_ok->measuredSize());
    placeAt(*m_ok, {.x = left + innerWidth - button.width, .y = top}, button);
}

void AlertDialog::paint(render::Painter& painter) const {
    painter.fillRect(bounds(), m_style.scrim);
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    painter.fillRoundedRect(m_panel, radii, m_style.panel);
    painter.strokeBorder(m_panel, radii, m_style.borderWidth, m_style.border);
}

core::AutomationInfo AlertDialog::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Panel,
                                .name = m_title->text(),
                                .state = core::AutomationState{.enabled = !m_dismissed},
                                .actions = {}};
}

void AlertDialog::dismiss() {
    if (m_dismissed) {
        return;
    }
    m_dismissed = true;
    m_ok->setEnabled(false);
    if (m_onDismiss) {
        m_onDismiss();
    }
}

} // namespace coil::widgets
