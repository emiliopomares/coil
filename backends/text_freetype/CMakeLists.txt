find_package(Freetype REQUIRED)
find_package(harfbuzz CONFIG REQUIRED)

# HarfBuzz and FreeType stay private: they never reach users of the backend (ADR-0018).
coil_add_backend(text_freetype
    SOURCES src/freetype_text_engine.cpp src/default_font.cpp src/system_fonts.cpp
            src/utf8.cpp
    DEPENDS coil::render
    PRIVATE_DEPENDS Freetype::Freetype harfbuzz::harfbuzz)

# The default font and its licence, compiled in as byte arrays (SPEC-0032 Q2).
function(coil_text_freetype_embed input function kind)
    set(output ${CMAKE_CURRENT_BINARY_DIR}/embedded/${function}.cpp)
    add_custom_command(OUTPUT ${output}
        COMMAND ${CMAKE_COMMAND} -DINPUT=${input} -DOUTPUT=${output} -DFUNCTION=${function}
                -DKIND=${kind} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_file.cmake
        DEPENDS ${input} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_file.cmake
        COMMENT "Embedding ${input}"
        VERBATIM)
    target_sources(coil_text_freetype PRIVATE ${output})
endfunction()
coil_text_freetype_embed(${CMAKE_CURRENT_SOURCE_DIR}/fonts/Inter-Regular.ttf interRegularTtf bytes)
coil_text_freetype_embed(${CMAKE_CURRENT_SOURCE_DIR}/fonts/OFL.txt interOflText text)

add_subdirectory(tests)
