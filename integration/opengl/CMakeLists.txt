# GPU tests for render_opengl (ADR-0020 decision 8). A composition root, like examples/: it combines
# platform_sdl3 (which creates the GL context) with the GL and software renderers. They need a real
# GL 4.1 context; with COIL_GPU_TESTS on they fail, never skip, when none can be created.
add_executable(coil_integration_opengl_tests
    gl_harness.cpp
    opengl_contract_test.cpp
    opengl_parity_test.cpp
    opengl_text_test.cpp
    opengl_host_state_test.cpp
    opengl_ui_window_test.cpp
    opengl_surface_test.cpp)
target_link_libraries(coil_integration_opengl_tests PRIVATE
    coil::core coil::platform_sdl3 coil::render_opengl coil::render_software coil::text_freetype coil::render_contract
    GTest::gtest_main)
target_compile_definitions(coil_integration_opengl_tests PRIVATE
    COIL_TEXT_FREETYPE_TEST_DATA="${PROJECT_SOURCE_DIR}/backends/text_freetype/tests/data")
coil_set_warnings(coil_integration_opengl_tests)
if(APPLE)
    target_link_options(coil_integration_opengl_tests PRIVATE LINKER:-no_warn_duplicate_libraries)
endif()
# The viewport demo's grid, when the examples are built.
if(TARGET coil::example_viewport_gl)
    target_sources(coil_integration_opengl_tests PRIVATE opengl_grid_test.cpp)
    target_link_libraries(coil_integration_opengl_tests PRIVATE coil::example_viewport_gl)
endif()
gtest_discover_tests(coil_integration_opengl_tests PROPERTIES LABELS gpu TIMEOUT 60)
