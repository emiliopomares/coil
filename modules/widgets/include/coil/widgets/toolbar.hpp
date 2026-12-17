#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/actions.hpp>
#include <coil/widgets/image_view.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/pressable.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace coil::widgets {

struct ToolButtonStyle {
    render::Color hovered = render::Color::fromRgba8(0x3A, 0x3A, 0x44);
    render::Color pressed = render::Color::fromRgba8(0x26, 0x26, 0x2E);
    /// Behind a button that is switched on.
    render::Color checked = render::Color::fromRgba8(0x2B, 0x4F, 0x86);
    render::Color focusRing = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    /// Multiplies the picture's colours.
    render::Color tint = render::Color::fromRgba8(0xFF, 0xFF, 0xFF);
    float cornerRadius = 4.0F;
    float size = 30.0F;
    float iconSize = 18.0F;
    /// How opaque the picture is while disabled.
    float disabledOpacity = 0.35F;
};

/// A square button that shows a picture, and whether it is switched on. Automation: role Button,
/// name = its name, checked = whether it is on, action "press". UI thread only.
class ToolButton : public Pressable {
public:
    ToolButton(core::UiContext& context, std::string name, ToolButtonStyle style = {});

    /// The default, an empty picture, shows nothing.
    void setPicture(Picture picture);
    void setChecked(bool checked);

    [[nodiscard]] bool isChecked() const noexcept { return m_checked; }

    void setOnClick(std::function<void()> onClick);

protected:
    void clicked() override;
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    std::string m_name;
    ToolButtonStyle m_style;
    Picture m_picture;
    std::function<void()> m_onClick;
    bool m_checked = false;
};

struct ToolbarStyle {
    PanelStyle panel;
    ToolButtonStyle button;
    render::Color separator = render::Color::fromRgba8(0x3A, 0x3A, 0x48);
    /// Between neighbours, and around them.
    float spacing = 2.0F;
    float padding = 4.0F;
};

/// A row of tool buttons for actions, each with the action's label and shortcut as its tooltip.
/// Clicking one leaves the focus where it was, so that the action applies there. Other widgets can
/// be added between them with addChild. UI thread only.
class Toolbar : public LinearPanel {
public:
    /// Borrows `actions`, which must outlive the bar. Precondition: the style's sizes are finite
    /// and >= 0.
    Toolbar(core::UiContext& context, const ActionSet& actions, ToolbarStyle style = {});

    /// Adds a button for the action `id`. Precondition: the set has that action.
    ToolButton& addAction(platform::MenuCommand id, Picture picture = {});
    void addSeparator();

    /// The button of action `id`, e.g. to give it a picture for another display scale, or nullptr.
    [[nodiscard]] ToolButton* button(platform::MenuCommand id) const;

    /// Brings the buttons up to date with their actions. Cheap when nothing changed, so it may be
    /// called after every batch of input.
    void refresh();

protected:
    /// Keeps the padding inside the bar, so that its background covers it.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;

private:
    const ActionSet* m_actions;
    ToolbarStyle m_style;
    std::vector<std::pair<platform::MenuCommand, ToolButton*>> m_buttons; ///< Owned as children.
};

} // namespace coil::widgets
