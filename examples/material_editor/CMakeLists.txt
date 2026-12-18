# material_editor: a node editor for materials. Images from PNG files and procedural patterns go
# through colour maths and UV nodes into a material, and every node shows a live preview of its
# result. The editor is a library so tests can drive it through the fakes; only main.cpp chooses
# SDL3, the renderer (OpenGL, or software with --software), FreeType and the PNG decoder.
add_library(coil_example_material_editor
    texture.cpp material_graph.cpp image_library.cpp node_ops.cpp evaluator.cpp document.cpp
    node_layout.cpp canvas.cpp image_resize.cpp preview_surfaces.cpp shell.cpp editor.cpp sample.cpp
    material_file.cpp export_image.cpp file_commands.cpp app_shell.cpp material_editor_app.cpp)
add_library(coil::example_material_editor ALIAS coil_example_material_editor)
target_include_directories(coil_example_material_editor PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(coil_example_material_editor
    PUBLIC coil::foundation coil::tasks coil::platform coil::render coil::layout coil::core coil::widgets
           coil::automation)
coil_set_warnings(coil_example_material_editor)
# The per-pixel loops are too slow without optimisation to follow a dragged slider, so they are
# optimised in debug builds too.
if(NOT MSVC)
    set_source_files_properties(texture.cpp node_ops.cpp image_resize.cpp PROPERTIES COMPILE_OPTIONS -O2)
endif()

add_executable(material_editor main.cpp)
target_link_libraries(material_editor
    PRIVATE coil::example_material_editor coil::platform_sdl3 coil::render_opengl
            coil::render_software coil::text_freetype coil::image_spng coil_example_agent_access)
target_compile_definitions(material_editor
    PRIVATE COIL_MATERIAL_EDITOR_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
coil_set_warnings(material_editor)

add_subdirectory(tests)
