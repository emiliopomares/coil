# widget_gallery: the library's widgets in one window, styled from one Theme, for trying them out. A
# library so tests can drive it through the fakes; only main.cpp chooses SDL3, the renderer (OpenGL,
# or software with --software) and FreeType.
add_library(coil_example_widget_gallery widget_gallery.cpp)
add_library(coil::example_widget_gallery ALIAS coil_example_widget_gallery)
target_include_directories(coil_example_widget_gallery PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(coil_example_widget_gallery
    PUBLIC coil::foundation coil::platform coil::render coil::layout coil::core coil::widgets
           coil::automation)
coil_set_warnings(coil_example_widget_gallery)

add_executable(widget_gallery main.cpp)
target_link_libraries(widget_gallery
    PRIVATE coil::example_widget_gallery coil::platform_sdl3 coil::render_opengl
            coil::render_software coil::text_freetype coil::image_spng coil_example_agent_access)
coil_set_warnings(widget_gallery)

add_subdirectory(tests)
