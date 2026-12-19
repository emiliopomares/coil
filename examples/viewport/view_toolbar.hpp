#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace viewport_demo {

/// What a view toolbar button does.
enum class ViewAction : std::uint8_t { ZoomIn, ZoomOut, ResetView, ToggleIcons };

inline constexpr std::array<ViewAction, 4> kViewActions{
    ViewAction::ZoomIn, ViewAction::ZoomOut, ViewAction::ResetView, ViewAction::ToggleIcons};

/// "Zoom in", "Zoom out", "Reset view", "Scene icons".
[[nodiscard]] std::string_view nameOf(ViewAction action) noexcept;

/// The line drawing of `action`'s button centred on `centre`, to stroke: a plus, a minus, a house,
/// an eye.
[[nodiscard]] coil::render::Path actionShape(ViewAction action, coil::foundation::Point centre);

/// A floating column of round buttons in the top-right corner of a 3D view, in the style of a DCC
/// tool's navigation buttons: zoom in, zoom out, reset view and a scene-icons toggle, on a dark
/// translucent pill. The toggle is drawn in the accent colour while on. Lies over the view (e.g. as
/// a child of the Viewport widget) and takes only the points over its pill, so everything else
/// reaches the view. A button acts on a primary press and release over it (the press captures the
/// pointer); the pointer over a button lightens it and shows a pointing hand. Automation: role
/// Group, named "View controls", with its buttons ("zoom-in", "zoom-out", "reset-view" and
/// "scene-icons", role Button, offering "press"; the toggle is checked while on).
class ViewToolbar final : public coil::core::Widget {
public:
    static constexpr float kButtonSize = 28.0F;
    static constexpr float kGap = 4.0F;
    /// Between the view's top-right corner and the pill.
    static constexpr float kMargin = 10.0F;

    explicit ViewToolbar(coil::core::UiContext& context);

    /// The user clicked `action`'s button. Called inside the widget's event handling.
    void setOnAction(std::function<void(ViewAction)> onAction);

    /// Whether the scene-icons toggle is drawn on; does not call onAction.
    void setIconsShown(bool shown);

    [[nodiscard]] bool iconsShown() const noexcept { return m_iconsShown; }

    /// The pill around the buttons (root DIPs, from the last layout).
    [[nodiscard]] coil::foundation::Rect pillBounds() const noexcept;

    /// `action`'s button (root DIPs, from the last layout).
    [[nodiscard]] coil::foundation::Rect buttonBounds(ViewAction action) const noexcept;

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

    [[nodiscard]] std::optional<coil::platform::CursorShape>
    cursor(coil::foundation::Point position) const override;

protected:
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;
    [[nodiscard]] std::vector<coil::core::AutomationPart> automationParts() const override;
    /// Only over the pill.
    [[nodiscard]] bool hitTest(coil::foundation::Point position) const override;

private:
    [[nodiscard]] std::optional<ViewAction> actionAt(coil::foundation::Point position) const;

    std::function<void(ViewAction)> m_onAction;
    std::optional<ViewAction> m_hovered;
    std::optional<ViewAction> m_pressed;
    bool m_iconsShown = true;
};

} // namespace viewport_demo
