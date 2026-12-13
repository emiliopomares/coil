coil_add_module(docking
    SOURCES src/dock_model.cpp src/dock_space.cpp src/tab_stack_view.cpp
    DEPENDS coil::core coil::widgets coil::layout coil::render coil::platform)

add_subdirectory(tests)
