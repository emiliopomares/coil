coil_add_tests(example_click_me
    SOURCES click_me_test.cpp
    DEPENDS coil::platform_testing coil::render_testing
    TIMEOUT 30)

# The example executable is part of the default build (fails if the file does not exist).
add_test(NAME gate.examples.ClickMeBuilds
    COMMAND ${CMAKE_COMMAND} -E md5sum $<TARGET_FILE:click_me>)
