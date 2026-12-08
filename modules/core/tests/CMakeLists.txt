coil_add_tests(core SOURCES input_mapper_test.cpp widget_registry_test.cpp widget_tree_test.cpp widget_layout_test.cpp widget_paint_test.cpp automation_snapshot_test.cpp hit_test_test.cpp intent_routing_test.cpp pointer_capture_test.cpp hover_test.cpp focus_test.cpp recording_widget_test.cpp ui_window_test.cpp
    DEPENDS coil::core_testing coil::render_testing coil::platform_testing)
