coil_add_backend(render_opengl
    SOURCES src/gl_api.cpp src/glyph_atlas.cpp src/opengl_render_backend.cpp src/shape_batch.cpp
    DEPENDS coil::render coil::tasks)

add_subdirectory(tests)
