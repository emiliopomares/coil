coil_add_tests(example_viewport
    SOURCES orbit_camera_test.cpp camera_controller_test.cpp box_select_test.cpp content_model_test.cpp
            content_icons_test.cpp event_log_test.cpp console_view_test.cpp node_graph_test.cpp
            node_editor_test.cpp scene_icons_test.cpp scene_outline_test.cpp scene_history_test.cpp scene_details_test.cpp view_toolbar_test.cpp viewport_app_test.cpp
    DEPENDS coil::platform_testing coil::render_testing
    TIMEOUT 30)

# The example executable is part of the default build (fails if the file does not exist).
add_test(NAME gate.examples.ViewportBuilds
    COMMAND ${CMAKE_COMMAND} -E md5sum $<TARGET_FILE:viewport>)
target_compile_definitions(coil_example_viewport_tests
    PRIVATE COIL_VIEWPORT_CONTENT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../content")
