coil_add_tests(example_material_editor
    SOURCES texture_test.cpp material_graph_test.cpp evaluator_test.cpp
    DEPENDS coil::platform_testing coil::render_testing
    TIMEOUT 60)
