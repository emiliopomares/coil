#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/tree_view.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coil::widgets {

struct WidgetInspectorStyle {
    PanelStyle panel{.background = render::Color::fromRgba8(0x1E, 0x1E, 0x24),
                     .border = render::Color::fromRgba8(0x4A, 0x4A, 0x56)};
    ButtonStyle button;
    TreeViewStyle tree;
    TextStyle details;
    /// Around the widget that is selected or pointed at, and, mostly transparent, over it.
    render::Color mark = render::Color::fromRgba8(0x4C, 0x9A, 0xFF);
    float width = 320.0F;
    float spacing = 8.0F;
};

/// A tool for developers: the widgets of the window as a tree, and what the selected one says about
/// itself (core::AutomationInfo), in a pane at one side of the window. The selected widget is
/// marked in the window. "Pick" selects the next widget that is pressed there, which does not get
/// the press; Escape gives up.
///
/// Make it a child of a stacking root that covers the window, above everything but the tooltips,
/// and call follow() after each batch of input. It shows that root without itself. Closed, the
/// default, it draws nothing, lets every point through and costs nothing. UI thread only. Borrows
/// the shaper, which must outlive it.
class WidgetInspector final : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Fails as Label::create does.
    [[nodiscard]] static Expected<std::unique_ptr<WidgetInspector>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           const WidgetInspectorStyle& style);

    /// For create() only (passkey).
    WidgetInspector(ConstructionKey key, core::UiContext& context, render::Color mark, float width);

    void setOpen(bool open);

    [[nodiscard]] bool isOpen() const noexcept { return m_isOpen; }

    /// Shows what the widgets are like now; nothing while closed. Fails if a widget's name cannot
    /// be shown. Outside event handling only.
    [[nodiscard]] Expected<void> follow();

    /// The widget whose details are shown; null for none.
    [[nodiscard]] core::WidgetHandle selected() const noexcept { return m_selected; }

    /// Shows the details of `widget` from the next follow() on. The null handle: of none.
    void select(core::WidgetHandle widget);

    /// Opens it, and lets the user pick a widget in the window.
    void startPicking();

    [[nodiscard]] bool isPicking() const noexcept { return m_isPicking; }

    /// What the details say; empty for none.
    [[nodiscard]] const std::string& details() const noexcept { return m_details->text(); }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point position) const override;

protected:
    /// Takes no room of its own.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect area) override;
    void paint(render::Painter& painter) const override;
    /// While picking, every point.
    [[nodiscard]] bool hitTest(foundation::Point position) const override;

private:
    /// A row of the tree.
    struct Row {
        core::WidgetHandle widget;
        std::size_t depth = 0;
        std::string label;

        friend bool operator==(const Row&, const Row&) = default;
    };

    static void addRows(const core::AutomationNode& node, std::size_t depth,
                        std::vector<Row>& rows);
    /// The widget in the window under `position`, besides the inspector's own; null for none.
    [[nodiscard]] core::WidgetHandle widgetAt(foundation::Point position) const;
    /// The widget marked in the window.
    [[nodiscard]] core::WidgetHandle marked() const noexcept;

    Panel* m_pane = nullptr; ///< These are owned as children.
    TreeView* m_tree = nullptr;
    Label* m_details = nullptr;
    render::Color m_mark;
    float m_width;
    std::vector<Row> m_rows;
    core::WidgetHandle m_selected;
    core::WidgetHandle m_pointed; ///< While picking.
    /// Where the details say that the selected widget is.
    foundation::Rect m_saidBounds;
    bool m_isOpen = false;
    bool m_isPicking = false;
    bool m_isOnLeft = false;
};

} // namespace coil::widgets
