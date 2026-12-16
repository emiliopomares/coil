# material_editor: a node editor for materials. Images from PNG files and procedural patterns go
# through colour maths and UV nodes into a material, and every node shows a live preview of its
# result. The editor is a library so tests can drive it through the fakes.
add_library(coil_example_material_editor
    texture.cpp material_graph.cpp image_library.cpp node_ops.cpp evaluator.cpp)
add_library(coil::example_material_editor ALIAS coil_example_material_editor)
target_include_directories(coil_example_material_editor PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(coil_example_material_editor
    PUBLIC coil::foundation coil::platform coil::render coil::layout coil::core coil::widgets)
coil_set_warnings(coil_example_material_editor)

add_subdirectory(tests)
