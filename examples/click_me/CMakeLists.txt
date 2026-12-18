# click_me: Milestone 2, a "Click me" button and a counter label on UiWindow. The app logic is a
# library so tests can drive it through the fakes; only main.cpp chooses SDL3, the renderer
# (OpenGL, or software with --software) and FreeType.
add_library(coil_example_click_me click_me.cpp)
add_library(coil::example_click_me ALIAS coil_example_click_me)
target_include_directories(coil_example_click_me PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(coil_example_click_me
    PUBLIC coil::foundation coil::platform coil::render coil::layout coil::core coil::widgets
           coil::automation)
coil_set_warnings(coil_example_click_me)

add_executable(click_me main.cpp)
target_link_libraries(click_me
    PRIVATE coil::example_click_me coil::platform_sdl3 coil::render_opengl coil::render_software
            coil::text_freetype coil_example_agent_access)
coil_set_warnings(click_me)

add_subdirectory(tests)
