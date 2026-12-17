#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/label.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coil::widgets {

/// How an alert dialog looks.
struct AlertDialogStyle {
    TextStyle title;
    TextStyle message;
    ButtonStyle button;
    /// Drawn over everything behind the dialog.
    render::Color scrim = render::Color::fromRgba8(0x00, 0x00, 0x00, 0x99);
    render::Color panel = render::Color::fromRgba8(0x26, 0x26, 0x2E);
    render::Color border = render::Color::fromRgba8(0x44, 0x44, 0x50);
    float borderWidth = 1.0F;
    float cornerRadius = 8.0F;
    /// Between the panel's edge and its contents.
    float padding = 20.0F;
    /// Between the title, the message and the button row.
    float spacing = 12.0F;
    /// The narrowest the panel gets, and the least room kept between it and the dialog's edges.
    float minPanelWidth = 280.0F;
    float margin = 24.0F;
    /// The message wraps at this width, or sooner where there is less room.
    float maxMessageWidth = 420.0F;
    /// Under it; none by default.
    render::Shadow shadow;
};

/// A modal dialog: fills its bounds with a scrim and shows a centred panel with a title, a
/// message and a row of buttons, by default one that says OK. While it is in the tree, on top of
/// the other widgets (e.g. the last child of a stacking root), nothing behind it gets pointer
/// input; keyboard navigation does not leave it. A button (click or Activate) and Cancel (Escape)
/// dismiss it by calling onDismiss once; the dialog then ignores further input. Tab and the arrow
/// keys move among its buttons. It never removes itself: onDismiss runs inside the dialog's own
/// event handling, so the owner removes it afterwards (e.g. after the current input batch), never
/// from within onDismiss. Give okButton() focus when showing it. Automation: role Panel, name = the
/// title. UI thread only. Borrows `shaper`, which must outlive the dialog.
class AlertDialog : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// A dialog showing `title`, `message` and `buttons`, left to right; the last one is the
    /// default, for okButton(). Fails as Label::create does. Precondition: on the context's UI
    /// thread; the style's sizes are finite and >= 0; `buttons` is not empty.
    [[nodiscard]] static Expected<std::unique_ptr<AlertDialog>>
    create(core::UiContext& context, const render::TextShaper& shaper, AlertDialogStyle style,
           std::string title, std::string message,
           const std::vector<std::string>& buttons = {"OK"});

    /// For create() only (passkey).
    AlertDialog(ConstructionKey key, core::UiContext& context, AlertDialogStyle style);

    /// Called once, on the first OK or Cancel, on the UI thread. Replaces any earlier callback.
    void setOnDismiss(std::function<void()> onDismiss);

    /// The button that dismissed it, by its place in the row; nullopt before that, or after Cancel.
    [[nodiscard]] std::optional<std::size_t> choice() const noexcept { return m_choice; }

    /// True once OK or Cancel dismissed it.
    [[nodiscard]] bool isDismissed() const noexcept { return m_dismissed; }

    [[nodiscard]] Label& title() const noexcept { return *m_title; }

    [[nodiscard]] Label& message() const noexcept { return *m_message; }

    [[nodiscard]] Button& okButton() const noexcept { return *m_buttons.back(); }

    /// The button at `index` in the row. Precondition: it exists.
    [[nodiscard]] Button& button(std::size_t index) const { return *m_buttons.at(index); }

    /// The panel's rectangle from the last layout.
    [[nodiscard]] foundation::Rect panelBounds() const noexcept { return m_panel; }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// All the room it is given (the scrim covers it), or the panel's natural size if unbounded.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Centres the panel and places the title, the message and the right-aligned button in it.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// Measures the children, and returns the panel's size around them. The message wraps to keep
    /// the panel within `maxWidth`.
    [[nodiscard]] foundation::Size panelSize(float maxWidth);
    void dismiss(std::optional<std::size_t> choice);
    /// The size of the button row at the buttons' measured sizes.
    [[nodiscard]] foundation::Size buttonRow() const;
    /// Asks for focus on the next or previous button, going around; handled in any case.
    [[nodiscard]] core::Reply moveFocus(const core::Navigate& navigate) const;

    AlertDialogStyle m_style;
    Label* m_title = nullptr;       ///< Owned as a child.
    Label* m_message = nullptr;     ///< Owned as a child.
    std::vector<Button*> m_buttons; ///< Owned as children, in row order. Never empty.
    std::optional<std::size_t> m_choice;
    std::function<void()> m_onDismiss;
    foundation::Rect m_panel{};
    bool m_dismissed = false;
};

} // namespace coil::widgets
