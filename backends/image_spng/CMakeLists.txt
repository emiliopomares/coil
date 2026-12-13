find_package(SPNG CONFIG REQUIRED)

# libspng and zlib stay private: they never reach users of the backend (ADR-0018 O-9).
coil_add_backend(image_spng
    SOURCES src/png.cpp
    DEPENDS coil::foundation
    PRIVATE_DEPENDS $<IF:$<TARGET_EXISTS:spng::spng>,spng::spng,spng::spng_static>)

add_subdirectory(tests)
