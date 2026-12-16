coil_add_module(widgets
    SOURCES src/alert_dialog.cpp src/button.cpp src/context_menu.cpp src/dropdown.cpp src/image_view.cpp src/label.cpp src/panels.cpp src/scroll_view.cpp src/splitter.cpp src/text_buffer.cpp src/text_field.cpp src/theme.cpp src/tooltip_layer.cpp src/tree_view.cpp src/viewport.cpp
    DEPENDS coil::core coil::layout coil::platform coil::render)

add_subdirectory(tests)
