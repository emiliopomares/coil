coil_add_tests(example_viewport
    SOURCES orbit_camera_test.cpp camera_controller_test.cpp viewport_app_test.cpp
    DEPENDS coil::platform_testing coil::render_testing
    TIMEOUT 30)

# The example executable is part of the default build (fails if the file does not exist).
add_test(NAME gate.examples.ViewportBuilds
    COMMAND ${CMAKE_COMMAND} -E md5sum $<TARGET_FILE:viewport>)
