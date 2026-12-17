# frame_cost: what a frame of a large user interface costs, in milliseconds and draw commands. Build
# it with the release preset. The scenes are a library so that tests can limit what they draw; only
# main.cpp chooses SDL3 (with a hidden window), the renderers and FreeType.
add_library(coil_example_frame_cost frame_cost.cpp)
add_library(coil::example_frame_cost ALIAS coil_example_frame_cost)
target_include_directories(coil_example_frame_cost PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(coil_example_frame_cost
    PUBLIC coil::foundation coil::platform coil::render coil::layout coil::core coil::widgets)
coil_set_warnings(coil_example_frame_cost)

add_executable(frame_cost main.cpp)
target_link_libraries(frame_cost
    PRIVATE coil::example_frame_cost coil::platform_sdl3 coil::render_opengl
            coil::render_software coil::text_freetype)
coil_set_warnings(frame_cost)

add_subdirectory(tests)
