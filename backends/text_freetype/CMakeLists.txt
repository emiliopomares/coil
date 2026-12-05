find_package(Freetype REQUIRED)
find_package(harfbuzz CONFIG REQUIRED)

# HarfBuzz and FreeType stay private: they never reach users of the backend (ADR-0018).
coil_add_backend(text_freetype
    SOURCES src/freetype_text_engine.cpp
    DEPENDS coil::render
    PRIVATE_DEPENDS Freetype::Freetype harfbuzz::harfbuzz)

add_subdirectory(tests)
