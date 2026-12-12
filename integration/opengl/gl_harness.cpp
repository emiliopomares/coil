#include "gl_harness.hpp"

#include <coil/foundation/error.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/platform_sdl3/sdl_gl_context.hpp>
#include <coil/platform_sdl3/sdl_window_system.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>

#include <expected>
#include <memory>
#include <utility>

namespace gpu_tests {

coil::Expected<std::unique_ptr<GlHarness>>
GlHarness::create(const coil::render::FontRasterizer* glyphs) {
    auto harness = std::make_unique<GlHarness>();
    auto windows = coil::platform_sdl3::createSdlWindowSystem(
        {.videoDriver = {}, .openGl = true, .hiddenWindows = true});
    if (!windows) {
        return std::unexpected{windows.error()};
    }
    harness->windows = std::move(*windows);
    const auto window =
        harness->windows->createWindow({.title = "gpu test", .size = {.width = 64, .height = 64}});
    if (!window) {
        return std::unexpected{window.error()};
    }
    harness->window = *window;
    auto context = coil::platform_sdl3::createGlContext(*harness->windows, *window);
    if (!context) {
        return std::unexpected{context.error()};
    }
    harness->context = std::move(*context);
    auto renderer = coil::render_opengl::OpenGlRenderBackend::create(
        &coil::platform_sdl3::SdlGlContext::procAddress, glyphs);
    if (!renderer) {
        return std::unexpected{renderer.error()};
    }
    harness->m_renderer = std::move(*renderer);
    return harness;
}

} // namespace gpu_tests
