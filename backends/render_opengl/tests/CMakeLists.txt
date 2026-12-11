# CPU-side tests: no GL context needed (ADR-0020 decision 8). GPU tests are in integration/opengl.
coil_add_tests(render_opengl
    SOURCES gl_api_test.cpp glyph_atlas_test.cpp shape_batch_test.cpp
    DEPENDS coil::render_testing)
