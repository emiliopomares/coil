coil_add_module(core
    SOURCES src/automation.cpp src/input_mapper.cpp src/routing.cpp src/ui_context.cpp src/widget.cpp
    DEPENDS coil::foundation coil::layout coil::platform coil::render)

add_subdirectory(tests)
