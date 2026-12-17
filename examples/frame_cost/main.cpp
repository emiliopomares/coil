#include "frame_cost.hpp"

#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/system_clock.hpp>
#include <coil/platform_sdl3/sdl_gl_context.hpp>
#include <coil/platform_sdl3/sdl_window_system.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>
#include <coil/render_software/software_render_backend.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <cstdio>
#include <iostream>
#include <string_view>
#include <vector>

namespace {

using coil::foundation::Expected;

/// Prints "frame_cost: <Code>: <message>" to stderr. Cannot throw.
void reportError(const coil::Error& error) noexcept {
    const auto write = [](std::string_view text) {
        // A failed write to stderr cannot be reported anywhere.
        static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
    };
    write("frame_cost: ");
    write(coil::foundation::toString(error.code()));
    write(": ");
    write(error.message());
    write("\n");
}

} // namespace

/// Prints what frames of large user interfaces cost with both renderers. Shows no window.
int main() {
    const auto text = coil::text_freetype::createFreeTypeTextEngine();
    if (!text) {
        reportError(text.error());
        return 1;
    }
    const auto font = (*text)->loadFont(coil::text_freetype::defaultFontData());
    if (!font) {
        reportError(font.error());
        return 1;
    }
    coil::core::UiContext context;
    const Expected<std::vector<frame_cost::Scene>> scenes =
        frame_cost::makeScenes(context, **text, *font);
    if (!scenes) {
        reportError(scenes.error());
        return 1;
    }
    coil::render_software::SoftwareRenderBackend software{**text};
    const coil::platform::SystemClock clock;
    if (Expected<void> done =
            frame_cost::report(std::cout, "Software renderer (ms)", *scenes, software, clock);
        !done) {
        reportError(done.error());
        return 1;
    }
    const auto windows = coil::platform_sdl3::createSdlWindowSystem(
        {.videoDriver = {}, .openGl = true, .hiddenWindows = true});
    if (!windows) {
        reportError(windows.error());
        return 1;
    }
    const auto window =
        (*windows)->createWindow({.title = {}, .size = {.width = 64, .height = 64}});
    if (!window) {
        reportError(window.error());
        return 1;
    }
    const auto gl = coil::platform_sdl3::createGlContext(**windows, *window);
    if (!gl) {
        reportError(gl.error());
        return 1;
    }
    const auto renderer = coil::render_opengl::OpenGlRenderBackend::create(
        &coil::platform_sdl3::SdlGlContext::procAddress, text->get());
    if (!renderer) {
        reportError(renderer.error());
        return 1;
    }
    const Expected<void> done =
        frame_cost::report(std::cout, "OpenGL renderer (ms)", *scenes, **renderer, clock);
    if (!done) {
        reportError(done.error());
        return 1;
    }
    return 0;
}
