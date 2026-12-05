coil_add_backend(render_software
    SOURCES src/glyph_cache.cpp src/rasterizer.cpp src/software_render_backend.cpp
    DEPENDS coil::render)

add_subdirectory(tests)
