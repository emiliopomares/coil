#pragma once

#include <coil/platform/clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/widgets/alert_dialog.hpp>
#include <coil/widgets/breadcrumbs.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/checkbox.hpp>
#include <coil/widgets/color_picker.hpp>
#include <coil/widgets/context_menu.hpp>
#include <coil/widgets/curve_editor.hpp>
#include <coil/widgets/details_panel.hpp>
#include <coil/widgets/drag_layer.hpp>
#include <coil/widgets/dropdown.hpp>
#include <coil/widgets/expander.hpp>
#include <coil/widgets/graph_canvas.hpp>
#include <coil/widgets/item_view.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/menu_strip.hpp>
#include <coil/widgets/notification_layer.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/popup.hpp>
#include <coil/widgets/scroll_view.hpp>
#include <coil/widgets/slider.hpp>
#include <coil/widgets/table_view.hpp>
#include <coil/widgets/timeline_view.hpp>
#include <coil/widgets/toolbar.hpp>
#include <coil/widgets/tooltip_layer.hpp>
#include <coil/widgets/tree_view.hpp>
#include <coil/widgets/widget_inspector.hpp>

#include <chrono>

namespace coil::widgets {

/// One set of colours and sizes for a whole application, and the style of every widget made from
/// it. A plain value: change what differs, then pass the styles to the widgets. The defaults are
/// Coil's dark editor look. Widgets copy their style, so a later change to the theme does not reach
/// them.
struct Theme {
    render::FontId font;
    float fontSize = 13.0F;

    // Surfaces, darkest to lightest.
    render::Color canvas = render::Color::fromHex(0x15151AFFU);  ///< Behind content and grids.
    render::Color field = render::Color::fromHex(0x1B1B21FFU);   ///< Where values are entered.
    render::Color panel = render::Color::fromHex(0x1E1E24FFU);   ///< Panes and tool bars.
    render::Color popup = render::Color::fromHex(0x26262EFFU);   ///< Menus and dialogs.
    render::Color control = render::Color::fromHex(0x2E2E36FFU); ///< Buttons and drop-downs.
    render::Color hovered = render::Color::fromHex(0x3A3A44FFU);
    render::Color pressed = render::Color::fromHex(0x26262EFFU);
    render::Color border = render::Color::fromHex(0x4A4A56FFU);

    render::Color text = render::Color::fromHex(0xE8E8ECFFU);
    render::Color dimText = render::Color::fromHex(0x9A9AA6FFU);
    render::Color disabledText = render::Color::fromHex(0x6A6A7AFFU);
    /// What is chosen, filled or focused, and the text on it.
    render::Color accent = render::Color::fromHex(0x3B82F6FFU);
    render::Color onAccent = render::Color::fromHex(0xFFFFFFFFU);
    render::Color focusRing = render::Color::fromHex(0x8AB4F8FFU);
    render::Color selection = render::Color::fromHex(0x2B4F86FFU);
    /// What went well, what to look out for, and what went wrong or is not accepted.
    render::Color success = render::Color::fromHex(0x66BB6AFFU);
    render::Color warning = render::Color::fromHex(0xF2C230FFU);
    render::Color error = render::Color::fromHex(0xE5534BFFU);

    /// Of what floats over the rest: menus, lists, dialogs, tooltips and notifications.
    render::Shadow shadow{.color = render::Color::fromHex(0x00000099U),
                          .softness = 20.0F,
                          .offset = {.x = 0.0F, .y = 5.0F}};

    float cornerRadius = 4.0F;
    float rowHeight = 24.0F;
    /// Between neighbours, e.g. the fields of a panel.
    float spacing = 8.0F;
    /// How long things take to move; 0 for a user who wants no motion.
    platform::Clock::Duration motion = std::chrono::milliseconds{120};

    [[nodiscard]] TextStyle textStyle() const;
    [[nodiscard]] TextStyle dimTextStyle() const;
    /// A pane filled with the panel colour.
    [[nodiscard]] PanelStyle panelStyle() const;
    [[nodiscard]] ButtonStyle buttonStyle() const;
    /// For the one button that stands for what the user most likely wants.
    [[nodiscard]] ButtonStyle primaryButtonStyle() const;
    [[nodiscard]] DropdownStyle dropdownStyle() const;
    [[nodiscard]] ContextMenuStyle menuStyle() const;
    /// For a menu bar inside the window.
    [[nodiscard]] MenuStripStyle menuStripStyle() const;
    [[nodiscard]] TooltipStyle tooltipStyle() const;
    [[nodiscard]] DragLayerStyle dragLayerStyle() const;
    [[nodiscard]] AlertDialogStyle dialogStyle() const;
    [[nodiscard]] ScrollBarStyle scrollBarStyle() const;
    /// For lists and tiles.
    [[nodiscard]] ItemViewStyle itemViewStyle() const;
    [[nodiscard]] TableViewStyle tableStyle() const;
    [[nodiscard]] TreeViewStyle treeStyle() const;
    /// For text and number fields, and search boxes.
    [[nodiscard]] TextFieldStyle textFieldStyle() const;
    /// For checkboxes and radio groups.
    [[nodiscard]] CheckStyle checkStyle() const;
    [[nodiscard]] SliderStyle sliderStyle() const;
    [[nodiscard]] ProgressBarStyle progressBarStyle() const;
    [[nodiscard]] ToolbarStyle toolbarStyle() const;
    [[nodiscard]] NotificationStyle notificationStyle() const;
    [[nodiscard]] BreadcrumbsStyle breadcrumbsStyle() const;
    [[nodiscard]] PopupStyle popupStyle() const;
    [[nodiscard]] ColorPickerStyle colorPickerStyle() const;
    [[nodiscard]] ColorFieldStyle colorFieldStyle() const;
    [[nodiscard]] ExpanderStyle expanderStyle() const;
    [[nodiscard]] DetailsStyle detailsStyle() const;
    [[nodiscard]] GraphCanvasStyle graphCanvasStyle() const;
    [[nodiscard]] TimelineStyle timelineStyle() const;
    [[nodiscard]] CurveEditorStyle curveEditorStyle() const;
    [[nodiscard]] WidgetInspectorStyle inspectorStyle() const;
};

} // namespace coil::widgets
