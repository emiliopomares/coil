coil_add_tests(example_video_editor
    SOURCES model_test.cpp widgets_test.cpp video_editor_app_test.cpp
    DEPENDS coil::platform_testing coil::render_testing
    TIMEOUT 60)

# The example executable is part of the default build (fails if the file does not exist).
add_test(NAME gate.examples.VideoEditorBuilds
    COMMAND ${CMAKE_COMMAND} -E md5sum $<TARGET_FILE:video_editor>)
