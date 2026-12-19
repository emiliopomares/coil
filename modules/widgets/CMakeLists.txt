coil_add_module(widgets
    SOURCES src/actions.cpp src/alert_dialog.cpp src/breadcrumbs.cpp src/button.cpp src/checkbox.cpp src/color_model.cpp src/color_picker.cpp src/context_menu.cpp src/curve.cpp src/curve_editor.cpp src/details_panel.cpp src/drag_layer.cpp src/dropdown.cpp src/expander.cpp src/graph_canvas.cpp src/image_view.cpp src/item_drag.cpp src/item_selection.cpp src/item_view.cpp src/label.cpp src/rich_label.cpp src/menu_strip.cpp src/notification_layer.cpp src/number_field.cpp src/number_range.cpp src/panels.cpp src/popup.cpp src/scroll_view.cpp src/search_box.cpp src/slider.cpp src/splitter.cpp src/line_editor.cpp src/pressable.cpp src/table_view.cpp src/text_buffer.cpp src/text_cache.cpp src/text_field.cpp src/theme.cpp src/timeline_view.cpp src/toolbar.cpp src/tooltip_layer.cpp src/transform_gizmo.cpp src/transition.cpp src/tree_view.cpp src/viewport.cpp src/widget_inspector.cpp
    DEPENDS coil::core coil::layout coil::platform coil::render)

add_subdirectory(tests)
