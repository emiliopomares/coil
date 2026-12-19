# viewport: the ADR-0020 demo, an editor-like window with resizable panels around a 3D viewport
# showing an endless world grid, orbited, panned and zoomed with the pointer. The app logic (camera,
# input, layout, surface upkeep) is a library so tests can drive it through the fakes; the GL grid
# is a second library (GPU-tested in integration/opengl); main.cpp chooses SDL3, OpenGL and
# FreeType, and decodes the content browser's icons with libspng.
add_library(coil_example_viewport
    orbit_camera.cpp scene_outline.cpp scene_history.cpp scene_icons.cpp scene_details.cpp view_toolbar.cpp camera_controller.cpp box_select.cpp content_model.cpp content_icons.cpp content_browser.cpp
    event_log.cpp console_view.cpp node_graph.cpp node_canvas.cpp
    node_palette.cpp viewport_app.cpp)
add_library(coil::example_viewport ALIAS coil_example_viewport)
target_include_directories(coil_example_viewport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(coil_example_viewport
    PUBLIC coil::foundation coil::platform coil::render coil::layout coil::core coil::widgets
           coil::docking coil::automation)
coil_set_warnings(coil_example_viewport)

add_library(coil_example_viewport_gl grid_renderer.cpp)
add_library(coil::example_viewport_gl ALIAS coil_example_viewport_gl)
target_link_libraries(coil_example_viewport_gl PUBLIC coil::example_viewport coil::render_opengl)
coil_set_warnings(coil_example_viewport_gl)

add_executable(viewport main.cpp)
target_link_libraries(viewport
    PRIVATE coil::example_viewport coil::example_viewport_gl coil::platform_sdl3
            coil::text_freetype coil::image_spng coil_example_agent_access)
# The card icons, and the folder the content browser starts in unless one is given as argument.
target_compile_definitions(viewport PRIVATE
    COIL_VIEWPORT_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
    COIL_VIEWPORT_CONTENT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/content")
coil_set_warnings(viewport)

add_subdirectory(tests)
