coil_add_tests(platform_sdl3
    SOURCES sdl_window_system_test.cpp sdl_file_dialogs_test.cpp
    DEPENDS coil::platform_contract coil::platform_testing SDL3::SDL3
    TIMEOUT 30)
# The file dialogs are tested below the public header, with stand-ins for SDL's functions.
target_include_directories(coil_platform_sdl3_tests PRIVATE ${PROJECT_SOURCE_DIR}/backends/platform_sdl3/src)
if(APPLE)
    target_sources(coil_platform_sdl3_tests PRIVATE cocoa_menu_bar_test.mm)
    set_source_files_properties(cocoa_menu_bar_test.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    set_target_properties(coil_platform_sdl3_tests PROPERTIES OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED ON)
endif()

# AC-6: a translation unit including only the public header, built without SDL's include path.
add_library(coil_platform_sdl3_public_header_only OBJECT EXCLUDE_FROM_ALL public_header_only.cpp)
target_link_libraries(coil_platform_sdl3_public_header_only PRIVATE coil::platform_sdl3)
coil_set_warnings(coil_platform_sdl3_public_header_only)
add_test(NAME gate.platform_sdl3.AC6_PublicHeaderNeedsNoSdl
    COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target coil_platform_sdl3_public_header_only)
