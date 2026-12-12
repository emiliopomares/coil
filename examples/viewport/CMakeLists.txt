# viewport: the ADR-0020 demo, an editor-like window with resizable panels around a 3D viewport
# showing an endless world grid, orbited, panned and zoomed with the pointer. The app logic (camera,
# input, layout, surface upkeep) is a library so tests can drive it through the fakes; the GL grid
# is a second library (GPU-tested in integration/opengl); main.cpp chooses SDL3, OpenGL and
# FreeType.
add_library(coil_example_viewport orbit_camera.cpp camera_controller.cpp viewport_app.cpp)
add_library(coil::example_viewport ALIAS coil_example_viewport)
target_include_directories(coil_example_viewport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(coil_example_viewport
    PUBLIC coil::foundation coil::platform coil::render coil::layout coil::core coil::widgets)
coil_set_warnings(coil_example_viewport)

add_library(coil_example_viewport_gl grid_renderer.cpp)
add_library(coil::example_viewport_gl ALIAS coil_example_viewport_gl)
target_link_libraries(coil_example_viewport_gl PUBLIC coil::example_viewport coil::render_opengl)
coil_set_warnings(coil_example_viewport_gl)

add_executable(viewport main.cpp)
target_link_libraries(viewport
    PRIVATE coil::example_viewport coil::example_viewport_gl coil::platform_sdl3
            coil::text_freetype)
coil_set_warnings(viewport)

add_subdirectory(tests)
