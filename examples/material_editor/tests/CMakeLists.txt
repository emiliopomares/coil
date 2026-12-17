coil_add_tests(example_material_editor
    SOURCES texture_test.cpp material_graph_test.cpp evaluator_test.cpp document_test.cpp
            canvas_test.cpp previews_test.cpp editor_test.cpp export_image_test.cpp material_file_test.cpp material_editor_app_test.cpp
    DEPENDS coil::platform_testing coil::render_testing coil::tasks_testing
    TIMEOUT 60)

# The example executable is part of the default build (fails if the file does not exist).
add_test(NAME gate.examples.MaterialEditorBuilds
    COMMAND ${CMAKE_COMMAND} -E md5sum $<TARGET_FILE:material_editor>)
