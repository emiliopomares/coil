#pragma once

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/docking/dock_model.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace coil::docking {

class DockSpace;

/// Room above the tabs and left of the first one, in DIPs.
inline constexpr float kTabBarInset = 4.0F;
/// Room left and right of a tab's title, and above and below it.
inline constexpr float kTabPaddingX = 12.0F;
inline constexpr float kTabPaddingY = 6.0F;
/// Space between neighbouring tabs.
inline constexpr float kTabGap = 2.0F;
/// How far a pressed tab must move before it is dragged.
inline constexpr float kTabDragThreshold = 4.0F;

/// One tab stack of a DockSpace on screen (SPEC-0053): a bar of tabs, one per panel, the active
/// one highlighted, above the active panel's widget. Pressing a tab activates it; dragging it
/// reorders, re-docks or tears it off, as its DockSpace decides. Made only by its DockSpace,
/// which must outlive it. UI thread only.
class TabStackView final : public core::Widget {
public:
    /// Use DockSpace::addStack; public only for std::make_unique.
    TabStackView(core::UiContext& context, DockSpace& space, StackId stack);

    [[nodiscard]] StackId stack() const noexcept { return m_stack; }

    /// The tab bar's rectangle from the last layout.
    [[nodiscard]] foundation::Rect tabBarBounds() const noexcept { return m_bar; }

    /// Each tab's rectangle from the last layout, in tab order.
    [[nodiscard]] const std::vector<foundation::Rect>& tabBounds() const noexcept { return m_tabs; }

    /// The panel whose widget the view holds now, if any.
    [[nodiscard]] std::optional<PanelId> shownPanel() const noexcept { return m_shown; }

    /// The content area's rectangle from the last layout (below the tab bar).
    [[nodiscard]] foundation::Rect contentArea() const noexcept { return m_content; }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

    /// For DockSpace: gives up the shown panel's widget (nullptr if none).
    [[nodiscard]] std::unique_ptr<core::Widget> takeShown();
    /// For DockSpace: shows `widget` as `panel`'s content. Precondition: nothing is shown.
    void show(PanelId panel, std::unique_ptr<core::Widget> widget);

    /// For its overlay child: paints the dragged tab's ghost and the drop marks, over the panel.
    void paintMarks(render::Painter& painter) const;

protected:
    /// All the room it is given.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// The tab bar across the top, the tabs at their titles' widths; the panel below.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;
    /// Its tabs ("tab#<panel id>", role Tab, named after the panel, selected while active,
    /// offering "press"), so that panels in the background can be found and brought forward.
    [[nodiscard]] std::vector<core::AutomationPart> automationParts() const override;

private:
    struct Press {
        PanelId panel;
        foundation::Point at;
        foundation::Point grab; ///< The press point relative to the tab's top-left.
        bool dragging = false;
    };

    /// A context-menu request: passed to the DockSpace if it is on the tab bar.
    [[nodiscard]] core::Reply onContextMenu(const core::OpenContextMenu& request);
    /// The index of the tab under `position`, if any.
    [[nodiscard]] std::optional<std::size_t> tabAt(foundation::Point position) const;

    DockSpace* m_space;
    StackId m_stack;
    std::optional<PanelId> m_shown;
    core::Widget* m_shownWidget = nullptr; ///< Owned as a child; the shown panel's widget.
    core::Widget* m_marks = nullptr;       ///< Owned as the last child; paints drag feedback.
    std::optional<Press> m_press;
    foundation::Rect m_bar{};
    foundation::Rect m_content{};
    std::vector<foundation::Rect> m_tabs;
};

} // namespace coil::docking
