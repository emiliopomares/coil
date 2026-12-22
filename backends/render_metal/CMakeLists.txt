coil_add_backend(render_metal
    SOURCES src/glyph_atlas.cpp src/metal_render_backend.mm src/shape_batch.cpp
    DEPENDS coil::render coil::tasks)

set_source_files_properties(src/metal_render_backend.mm PROPERTIES
    COMPILE_OPTIONS "-fobjc-arc")

set_target_properties(coil_render_metal PROPERTIES
    OBJCXX_STANDARD 23
    OBJCXX_STANDARD_REQUIRED ON
    OBJCXX_EXTENSIONS OFF)

target_link_libraries(coil_render_metal PRIVATE
    "-framework Metal"
    "-framework QuartzCore"
    "-framework Foundation")
