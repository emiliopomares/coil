coil_add_module(core
    SOURCES src/automation.cpp src/command_router.cpp src/input_mapper.cpp src/property_store.cpp
            src/routing.cpp src/ui_context.cpp src/ui_window.cpp src/undo_history.cpp src/widget.cpp
    DEPENDS coil::foundation coil::layout coil::platform coil::render coil::tasks)

# Test-support library: RecordingWidget and intent builders (ADR-0003 Amendment 1, SPEC-0045).
# Linked only by test executables.
add_library(coil_core_testing testing/src/recording_widget.cpp)
add_library(coil::core_testing ALIAS coil_core_testing)
target_include_directories(coil_core_testing PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/testing/include)
target_link_libraries(coil_core_testing PUBLIC coil::core)
coil_set_warnings(coil_core_testing)

add_subdirectory(tests)
