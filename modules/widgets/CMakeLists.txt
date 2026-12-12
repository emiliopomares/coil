coil_add_module(widgets
    SOURCES src/button.cpp src/label.cpp src/splitter.cpp
    DEPENDS coil::core coil::layout coil::platform coil::render)

add_subdirectory(tests)
