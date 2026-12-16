coil_add_tests(example_widget_gallery
    SOURCES widget_gallery_test.cpp
    DEPENDS coil::platform_testing coil::render_testing
    TIMEOUT 60)

# The example executable is part of the default build (fails if the file does not exist).
add_test(NAME gate.examples.WidgetGalleryBuilds
    COMMAND ${CMAKE_COMMAND} -E md5sum $<TARGET_FILE:widget_gallery>)
