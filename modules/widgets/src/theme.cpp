#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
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
#include <coil/widgets/theme.hpp>
#include <coil/widgets/timeline_view.hpp>
#include <coil/widgets/toolbar.hpp>
#include <coil/widgets/tooltip_layer.hpp>
#include <coil/widgets/tree_view.hpp>
#include <coil/widgets/widget_inspector.hpp>

namespace coil::widgets {

TextStyle Theme::textStyle() const {
    return {.font = font, .size = fontSize, .color = text};
}

TextStyle Theme::dimTextStyle() const {
    return {.font = font, .size = fontSize, .color = dimText};
}

PanelStyle Theme::panelStyle() const {
    return {.background = panel, .border = {}};
}

ButtonStyle Theme::buttonStyle() const {
    ButtonStyle style;
    style.text = textStyle();
    style.disabledText = disabledText;
    style.normal = control;
    style.hovered = hovered;
    style.pressed = pressed;
    style.disabled = field;
    style.focusRing = focusRing;
    style.focusRingWidth = 1.0F;
    style.cornerRadius = cornerRadius;
    style.padding = foundation::Insets{.left = 12.0F, .top = 5.0F, .right = 12.0F, .bottom = 5.0F};
    return style;
}

ButtonStyle Theme::primaryButtonStyle() const {
    const auto mixed = [](render::Color from, render::Color to, float share) {
        return render::Color{.r = from.r + ((to.r - from.r) * share),
                             .g = from.g + ((to.g - from.g) * share),
                             .b = from.b + ((to.b - from.b) * share),
                             .a = from.a};
    };
    ButtonStyle style = buttonStyle();
    style.text.color = onAccent;
    style.normal = accent;
    style.hovered = mixed(accent, onAccent, 0.15F);
    style.pressed = mixed(accent, canvas, 0.25F);
    style.focusRing = onAccent;
    return style;
}

TextFieldStyle Theme::textFieldStyle() const {
    TextFieldStyle style;
    style.text = textStyle();
    style.placeholder = disabledText;
    style.disabledText = disabledText;
    style.background = field;
    style.border = border;
    style.focusedBorder = focusRing;
    style.invalidBorder = error;
    style.selection = selection;
    style.cornerRadius = cornerRadius;
    return style;
}

CheckStyle Theme::checkStyle() const {
    CheckStyle style;
    style.text = textStyle();
    style.disabledText = disabledText;
    style.background = field;
    style.border = border;
    style.hoveredBorder = dimText;
    style.focusRing = focusRing;
    style.checked = accent;
    style.mark = onAccent;
    style.rowHeight = rowHeight;
    return style;
}

SliderStyle Theme::sliderStyle() const {
    SliderStyle style;
    style.track = control;
    style.fill = accent;
    style.thumb = text;
    style.disabled = border;
    style.focusRing = focusRing;
    return style;
}

ProgressBarStyle Theme::progressBarStyle() const {
    ProgressBarStyle style;
    style.track = control;
    style.fill = accent;
    return style;
}

ToolbarStyle Theme::toolbarStyle() const {
    ToolbarStyle style;
    style.panel = panelStyle();
    style.button.hovered = hovered;
    style.button.pressed = pressed;
    style.button.checked = selection;
    style.button.focusRing = focusRing;
    style.button.cornerRadius = cornerRadius;
    style.separator = border;
    return style;
}

DropdownStyle Theme::dropdownStyle() const {
    DropdownStyle style;
    style.text = textStyle();
    style.normal = control;
    style.hovered = hovered;
    style.active = pressed;
    style.border = border;
    style.focusRing = focusRing;
    style.focusRingWidth = 1.0F;
    style.cornerRadius = cornerRadius;
    style.arrow = dimText;
    style.listBackground = popup;
    style.listBorder = border;
    style.highlightedRow = accent;
    style.shadow = shadow;
    return style;
}

ContextMenuStyle Theme::menuStyle() const {
    ContextMenuStyle style;
    style.text = textStyle();
    style.background = popup;
    style.border = border;
    style.cornerRadius = cornerRadius;
    style.highlightedRow = accent;
    style.disabledText = disabledText;
    style.separator = border;
    style.shadow = shadow;
    return style;
}

DragLayerStyle Theme::dragLayerStyle() const {
    DragLayerStyle style;
    style.text = textStyle();
    style.border = border;
    style.cornerRadius = cornerRadius;
    style.shadow = shadow;
    return style;
}

MenuStripStyle Theme::menuStripStyle() const {
    MenuStripStyle style;
    style.text = textStyle();
    style.background = panel;
    style.hovered = control;
    style.open = hovered;
    style.menu = menuStyle();
    style.cornerRadius = cornerRadius;
    return style;
}

TooltipStyle Theme::tooltipStyle() const {
    TooltipStyle style;
    style.text = textStyle();
    style.background = popup;
    style.border = border;
    style.cornerRadius = cornerRadius;
    style.shadow = shadow;
    return style;
}

AlertDialogStyle Theme::dialogStyle() const {
    AlertDialogStyle style;
    style.title = textStyle();
    style.title.size = fontSize + 2.0F;
    style.message = dimTextStyle();
    style.button = buttonStyle();
    style.panel = popup;
    style.border = border;
    style.shadow = shadow;
    return style;
}

ScrollBarStyle Theme::scrollBarStyle() const {
    ScrollBarStyle style;
    style.track = canvas;
    style.thumb = hovered;
    style.hoveredThumb = border;
    return style;
}

ItemViewStyle Theme::itemViewStyle() const {
    ItemViewStyle style;
    style.background = field;
    style.hovered = control;
    style.selected = hovered;
    style.focusedSelected = selection;
    style.bar = scrollBarStyle();
    return style;
}

TableViewStyle Theme::tableStyle() const {
    TableViewStyle style;
    style.title = dimTextStyle();
    style.header = control;
    style.hoveredTitle = hovered;
    style.line = border;
    style.arrow = dimText;
    style.headerHeight = rowHeight;
    style.rowHeight = rowHeight;
    style.rows = itemViewStyle();
    return style;
}

ExpanderStyle Theme::expanderStyle() const {
    ExpanderStyle style;
    style.title = textStyle();
    style.header = control;
    style.hoveredHeader = hovered;
    style.arrow = dimText;
    style.focusRing = focusRing;
    style.headerHeight = rowHeight;
    style.duration = motion;
    return style;
}

NotificationStyle Theme::notificationStyle() const {
    NotificationStyle style;
    style.text = textStyle();
    style.action = focusRing;
    style.background = popup;
    style.border = border;
    style.close = dimText;
    style.info = accent;
    style.success = success;
    style.warning = warning;
    style.error = error;
    style.spacing = spacing;
    style.shadow = shadow;
    style.fade = motion;
    return style;
}

BreadcrumbsStyle Theme::breadcrumbsStyle() const {
    BreadcrumbsStyle style;
    style.text = dimTextStyle();
    style.current = text;
    style.hoveredPart = hovered;
    style.arrow = disabledText;
    style.focusRing = focusRing;
    style.cornerRadius = cornerRadius;
    style.height = rowHeight;
    return style;
}

PopupStyle Theme::popupStyle() const {
    PopupStyle style;
    style.background = popup;
    style.border = border;
    style.shadow = shadow;
    style.fade = motion;
    return style;
}

ColorPickerStyle Theme::colorPickerStyle() const {
    ColorPickerStyle style;
    style.field = textFieldStyle();
    style.border = border;
    style.focusRing = focusRing;
    style.spacing = spacing;
    return style;
}

ColorFieldStyle Theme::colorFieldStyle() const {
    ColorFieldStyle style;
    style.picker = colorPickerStyle();
    style.popup = popupStyle();
    style.border = border;
    style.hoveredBorder = dimText;
    style.focusRing = focusRing;
    style.cornerRadius = cornerRadius;
    style.size.height = rowHeight - 2.0F;
    return style;
}

DetailsStyle Theme::detailsStyle() const {
    DetailsStyle style;
    style.name = dimTextStyle();
    style.value = textStyle();
    style.field = textFieldStyle();
    style.check = checkStyle();
    style.dropdown = dropdownStyle();
    style.color = colorFieldStyle();
    style.section = expanderStyle();
    style.asset =
        AssetFieldStyle{.text = textStyle(),
                        .noneText = dimText,
                        .background = field,
                        .border = border,
                        .accepting = render::Color::fromHex(0x4C9AFFFFU),
                        .acceptingWidth = 2.0F,
                        .clear = dimText,
                        .clearHovered = hovered,
                        .cornerRadius = cornerRadius,
                        .padding = {.left = 8.0F, .top = 4.0F, .right = 4.0F, .bottom = 4.0F}};
    return style;
}

TreeViewStyle Theme::treeStyle() const {
    TreeViewStyle style;
    style.text = textStyle();
    style.hoveredRow = control;
    style.selectedRow = hovered;
    style.focusedSelectedRow = selection;
    style.disclosure = dimText;
    style.guide = control;
    style.rename = textFieldStyle();
    style.rowHeight = rowHeight;
    return style;
}

GraphCanvasStyle Theme::graphCanvasStyle() const {
    GraphCanvasStyle style;
    style.text = textStyle();
    style.text.color = dimText;
    style.title = text;
    style.background = canvas;
    style.node = control;
    style.border = border;
    style.selected = focusRing;
    style.freePort = field;
    style.pendingWire = warning;
    style.target = success;
    style.minimap = panel;
    style.minimapView = text;
    return style;
}

TimelineStyle Theme::timelineStyle() const {
    TimelineStyle style;
    style.text = textStyle();
    style.dimText = dimText;
    style.lane = canvas;
    style.otherLane = field;
    style.header = control;
    style.border = border;
    style.playhead = warning;
    style.selected = onAccent;
    return style;
}

CurveEditorStyle Theme::curveEditorStyle() const {
    CurveEditorStyle style;
    style.text = dimTextStyle();
    style.text.size = fontSize * 0.8F;
    style.background = field;
    style.grid = control;
    style.line = text;
    style.key = text;
    style.selected = warning;
    style.disabled = disabledText;
    style.focusRing = focusRing;
    style.cornerRadius = cornerRadius;
    return style;
}

WidgetInspectorStyle Theme::inspectorStyle() const {
    WidgetInspectorStyle style;
    style.panel = panelStyle();
    style.panel.border = border;
    style.button = buttonStyle();
    style.tree = treeStyle();
    style.details = dimTextStyle();
    style.mark = accent;
    style.spacing = spacing;
    return style;
}

} // namespace coil::widgets
