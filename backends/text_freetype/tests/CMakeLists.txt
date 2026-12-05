coil_add_tests(text_freetype
    SOURCES freetype_text_engine_test.cpp
    DEPENDS coil::render_contract)

# AC-8: a translation unit including only the public header, built without FreeType's or
# HarfBuzz's include paths.
add_library(coil_text_freetype_public_header_only OBJECT EXCLUDE_FROM_ALL public_header_only.cpp)
target_link_libraries(coil_text_freetype_public_header_only PRIVATE coil::text_freetype)
coil_set_warnings(coil_text_freetype_public_header_only)
add_test(NAME gate.text_freetype.AC8_PublicHeaderNeedsNoFreeType
    COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR}
            --target coil_text_freetype_public_header_only)
