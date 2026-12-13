coil_add_tests(image_spng SOURCES png_test.cpp)
target_compile_definitions(coil_image_spng_tests
    PRIVATE COIL_IMAGE_SPNG_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")

# A translation unit including only the public header, built without libspng's include path.
add_library(coil_image_spng_public_header_only OBJECT EXCLUDE_FROM_ALL public_header_only.cpp)
target_link_libraries(coil_image_spng_public_header_only PRIVATE coil::image_spng)
coil_set_warnings(coil_image_spng_public_header_only)
add_test(NAME gate.image_spng.PublicHeaderNeedsNoLibspng
    COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR}
            --target coil_image_spng_public_header_only)
