cmake_minimum_required(VERSION 3.28)

if("$ENV{VCPKG_ROOT}" STREQUAL "")
    message(FATAL_ERROR
        "VCPKG_ROOT is not set. Install vcpkg and export VCPKG_ROOT=<path to vcpkg> "
        "(see docs/specs/0001-build-skeleton.md, section 10.0).")
endif()

project(Coil VERSION 0.1.0 LANGUAGES CXX)
if(APPLE)
    enable_language(OBJCXX) # The macOS menu bar in backends/platform_sdl3 (ADR-0021).
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(COIL_BUILD_EXAMPLES "Build the example programs in examples/" ON)
# GPU tests need a real GL 4.1 context (ADR-0020 decision 8): on by default; turn off where none
# exists (for example a CI machine without a GPU). With it on, they fail rather than skip.
option(COIL_GPU_TESTS "Build and run the GPU tests in integration/" ON)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(CoilWarnings)
include(CoilSanitizers)
include(CoilModule)

enable_testing()
find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

add_subdirectory(modules/foundation)
add_subdirectory(modules/platform)
add_subdirectory(modules/layout)
add_subdirectory(modules/tasks)
add_subdirectory(modules/render)
add_subdirectory(modules/core)
add_subdirectory(modules/widgets)
add_subdirectory(modules/docking)
add_subdirectory(backends/image_spng)
add_subdirectory(backends/platform_sdl3)
add_subdirectory(backends/render_opengl)
add_subdirectory(backends/render_software)
add_subdirectory(backends/text_freetype)
if(COIL_BUILD_EXAMPLES)
    add_subdirectory(examples/hello_window)
    add_subdirectory(examples/boxes)
    add_subdirectory(examples/intents)
    add_subdirectory(examples/click_me)
    add_subdirectory(examples/viewport)
    add_subdirectory(examples/video_editor)
    add_subdirectory(examples/material_editor)
    add_subdirectory(examples/frame_cost)
    add_subdirectory(examples/widget_gallery)
endif()
if(COIL_GPU_TESTS)
    add_subdirectory(integration/opengl)
endif()
add_subdirectory(tests)
