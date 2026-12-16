coil_add_module(platform
    SOURCES src/clipboard.cpp src/clock.cpp src/input_source.cpp src/system_clock.cpp src/window_system.cpp src/app_runner.cpp src/own_loop_runner.cpp src/frame_scheduler.cpp src/menu_bar.cpp src/file_dialogs.cpp
    DEPENDS coil::foundation)

# Test-support library: fakes for the platform ports. Linked only by test executables.
add_library(coil_platform_testing testing/src/fake_clock.cpp testing/src/fake_window_system.cpp testing/src/fake_desktop.cpp)
add_library(coil::platform_testing ALIAS coil_platform_testing)
target_include_directories(coil_platform_testing PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/testing/include)
target_link_libraries(coil_platform_testing PUBLIC coil::platform)
coil_set_warnings(coil_platform_testing)

add_subdirectory(tests)
