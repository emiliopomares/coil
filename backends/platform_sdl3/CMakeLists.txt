find_package(SDL3 CONFIG REQUIRED)

coil_add_backend(platform_sdl3
    SOURCES src/sdl_window_system.cpp src/sdl_clipboard.cpp src/sdl_file_dialogs.cpp
            src/sdl_vulkan_context.cpp
    DEPENDS coil::platform
    PRIVATE_DEPENDS SDL3::SDL3)

if(APPLE)
    # SDL has no menu API: the macOS menu bar is AppKit's (ADR-0021).
    # Metal surface management uses CAMetalLayer / Metal frameworks.
    target_sources(coil_platform_sdl3 PRIVATE src/cocoa_menu_bar.mm src/sdl_metal_context.mm)
    set_source_files_properties(src/cocoa_menu_bar.mm src/sdl_metal_context.mm
        PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    set_target_properties(coil_platform_sdl3 PROPERTIES OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED ON)
    target_link_libraries(coil_platform_sdl3 PRIVATE
        "-framework AppKit"
        "-framework Metal"
        "-framework QuartzCore")
endif()

add_subdirectory(tests)
