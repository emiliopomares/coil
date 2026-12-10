#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <functional>
#include <memory>
#include <string>

namespace coil::widgets {

/// How a button looks in each state.
struct ButtonStyle {
    TextStyle text;
    /// Text colour while disabled (text.color otherwise).
    render::Color disabledText = render::Color::fromRgba8(0x8A, 0x8A, 0x93);
    render::Color normal = render::Color::fromRgba8(0x3B, 0x82, 0xF6);
    render::Color hovered = render::Color::fromRgba8(0x60, 0x9B, 0xF8);
    render::Color pressed = render::Color::fromRgba8(0x25, 0x63, 0xEB);
    render::Color disabled = render::Color::fromRgba8(0x3A, 0x3A, 0x42);
    /// Drawn around the content bounds while focused.
    render::Color focusRing = render::Color::fromRgba8(0xF5, 0xF5, 0xF5);
    float focusRingWidth = 2.0F;
    float cornerRadius = 6.0F;
    /// Between the content bounds and the label.
    foundation::Insets padding{.left = 16.0F, .top = 8.0F, .right = 16.0F, .bottom = 8.0F};
};

/// A labelled push button (EPIC-011): a background per state (normal, hovered, pressed, disabled,
/// plus a focus ring) and a centred Label child. Clicked by a primary pointer press and release
/// inside it, or by Activate while focused; never while disabled. A click calls the onClick
/// callback (ADR-0008 Amendment 1). Focusable while enabled. Automation: role Button, name = its
/// text, enabled and focused state, action "press". UI thread only.
class Button : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// A button showing `text`. Fails as Label::create does. Precondition: on the context's UI
    /// thread; `shaper` outlives the button.
    [[nodiscard]] static Expected<std::unique_ptr<Button>> create(core::UiContext& context,
                                                                  const render::TextShaper& shaper,
                                                                  ButtonStyle style,
                                                                  std::string text);

    /// For create() only (passkey).
    Button(ConstructionKey key, core::UiContext& context, ButtonStyle style);

    /// Called on each click, on the UI thread, synchronously: keep it fast. Replaces any earlier
    /// callback; an empty function clears it.
    void setOnClick(std::function<void()> onClick);

    /// Enables or disables the button (default enabled). Disabling ends a press and makes the
    /// button unfocusable; invalidates if the state changes.
    void setEnabled(bool enabled);

    [[nodiscard]] bool isEnabled() const noexcept { return m_enabled; }

    [[nodiscard]] bool isHovered() const noexcept { return m_hovered; }

    [[nodiscard]] bool isPressed() const noexcept { return m_pressed; }

    [[nodiscard]] bool isFocused() const noexcept { return m_focused; }

    /// The label child, e.g. to change the text.
    [[nodiscard]] Label& label() const noexcept { return *m_label; }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// Calls onClick, if set.
    void click() const;
    /// Sets `flag` to `value`, invalidating if it changed.
    void update(bool& flag, bool value);

    ButtonStyle m_style;
    Label* m_label = nullptr; ///< Owned as a child.
    std::function<void()> m_onClick;
    bool m_enabled = true;
    bool m_hovered = false;
    bool m_pressed = false;
    bool m_focused = false;
};

} // namespace coil::widgets
