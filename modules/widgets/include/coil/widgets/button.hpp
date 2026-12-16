#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/pressable.hpp>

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
/// plus a focus ring) and a centred Label child. A click (see Pressable) calls the onClick callback
/// (ADR-0008 Amendment 1). Automation: role Button, name = its text, enabled and focused state,
/// action "press". UI thread only.
class Button : public Pressable {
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

    /// The label child, e.g. to change the text.
    [[nodiscard]] Label& label() const noexcept { return *m_label; }

protected:
    /// Calls onClick, if set.
    void clicked() override;
    /// Also dims the text.
    void enabledChanged() override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    ButtonStyle m_style;
    Label* m_label = nullptr; ///< Owned as a child.
    std::function<void()> m_onClick;
};

} // namespace coil::widgets
