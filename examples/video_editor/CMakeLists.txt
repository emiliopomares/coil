# video_editor: a small video and image editor showing off vector paths and gradients (SPEC-0054):
# a timeline of procedurally drawn clips (plus PNG pictures dropped on a video track), a graded
# preview, a histogram (compound or RGB) and hue, saturation and lightness sliders. The app logic is
# a library so tests can drive it through the fakes; only main.cpp chooses SDL3, the renderer
# (OpenGL, or software with --software), FreeType and the PNG decoder.
add_library(coil_example_video_editor
    color_grade.cpp footage.cpp media.cpp timeline.cpp grade_slider.cpp histogram_view.cpp preview_view.cpp
    timeline_view.cpp video_editor_app.cpp)
add_library(coil::example_video_editor ALIAS coil_example_video_editor)
target_include_directories(coil_example_video_editor PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(coil_example_video_editor
    PUBLIC coil::foundation coil::platform coil::render coil::layout coil::core coil::widgets
           coil::automation)
coil_set_warnings(coil_example_video_editor)

add_executable(video_editor main.cpp)
target_link_libraries(video_editor
    PRIVATE coil::example_video_editor coil::platform_sdl3 coil::render_opengl
            coil::render_software coil::text_freetype coil::image_spng coil_example_agent_access)
coil_set_warnings(video_editor)

add_subdirectory(tests)
