coil_add_backend(render_vulkan
    SOURCES
        src/glyph_atlas.cpp
        src/shape_batch.cpp
        src/vk_api.cpp
        src/vulkan_render_backend.cpp
    DEPENDS coil::render coil::tasks)

find_package(Vulkan QUIET)

set(_coil_vk_include_dir "")
if(Vulkan_INCLUDE_DIR AND EXISTS "${Vulkan_INCLUDE_DIR}/vulkan/vulkan.h")
    set(_coil_vk_include_dir "${Vulkan_INCLUDE_DIR}")
elseif(DEFINED ENV{VULKAN_SDK} AND EXISTS "$ENV{VULKAN_SDK}/Include/vulkan/vulkan.h")
    set(_coil_vk_include_dir "$ENV{VULKAN_SDK}/Include")
elseif(EXISTS "C:/msys64/ucrt64/include/vulkan/vulkan.h")
    set(_coil_vk_include_dir "C:/msys64/ucrt64/include")
elseif(EXISTS "/usr/include/vulkan/vulkan.h")
    set(_coil_vk_include_dir "/usr/include")
endif()

if(NOT _coil_vk_include_dir)
    message(FATAL_ERROR "Vulkan headers (vulkan/vulkan.h) not found for coil_render_vulkan")
endif()

# Isolate Khronos Vulkan headers when discovered inside a MinGW/MSYS2 sysroot so MSVC
# never picks up MinGW's winnt.h ahead of the Windows SDK.
if(MSVC AND EXISTS "${_coil_vk_include_dir}/winnt.h")
    set(_coil_vk_isolated "${CMAKE_CURRENT_BINARY_DIR}/vk_headers_only")
    if(NOT EXISTS "${_coil_vk_isolated}/vulkan/vulkan.h")
        file(COPY "${_coil_vk_include_dir}/vulkan" DESTINATION "${_coil_vk_isolated}")
        if(EXISTS "${_coil_vk_include_dir}/vk_video")
            file(COPY "${_coil_vk_include_dir}/vk_video" DESTINATION "${_coil_vk_isolated}")
        endif()
    endif()
    set(_coil_vk_include_dir "${_coil_vk_isolated}")
endif()

set(COIL_VULKAN_INCLUDE_DIR "${_coil_vk_include_dir}" CACHE PATH "Isolated Vulkan headers include directory" FORCE)
target_include_directories(coil_render_vulkan PRIVATE "${_coil_vk_include_dir}")
target_compile_definitions(coil_render_vulkan PRIVATE VK_NO_PROTOTYPES)
