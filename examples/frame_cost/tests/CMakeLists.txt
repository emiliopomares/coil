coil_add_tests(example_frame_cost
    SOURCES frame_cost_test.cpp
    DEPENDS coil::platform_testing coil::render_testing
    TIMEOUT 60)

# The example executable is part of the default build (fails if the file does not exist).
add_test(NAME gate.examples.FrameCostBuilds
    COMMAND ${CMAKE_COMMAND} -E md5sum $<TARGET_FILE:frame_cost>)
