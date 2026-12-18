coil_add_module(automation
    SOURCES src/automation_service.cpp src/virtual_input.cpp
    DEPENDS coil::core coil::platform)

add_subdirectory(tests)
