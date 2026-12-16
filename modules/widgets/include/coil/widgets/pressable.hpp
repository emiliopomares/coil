#pragma once

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>

namespace coil::widgets {

/// The base of widgets that are clicked: by a primary pointer press and release inside the widget,
/// or by Activate while focused; never while disabled. Cancel ends a press without a click. Keeps
/// the state such widgets are drawn in, also while disabled, so that they look right when enabled
/// again. Focusable. UI thread only.
class Pressable : public core::Widget {
public:
    [[nodiscard]] bool isHovered() const noexcept { return m_hovered; }

    [[nodiscard]] bool isPressed() const noexcept { return m_pressed; }

    [[nodiscard]] bool isFocused() const noexcept { return m_focused; }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    explicit Pressable(core::UiContext& context);

    /// What a click does.
    virtual void clicked() = 0;
    /// Disabling ends a press.
    void enabledChanged() override;

private:
    /// Sets `flag` to `value`, invalidating if it changed.
    void update(bool& flag, bool value);

    bool m_hovered = false;
    bool m_pressed = false;
    bool m_focused = false;
};

} // namespace coil::widgets
