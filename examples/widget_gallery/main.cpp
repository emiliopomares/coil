#include "widget_gallery.hpp"

#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/image_spng/png.hpp>
#include <coil/platform/system_clock.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/platform_sdl3/sdl_gl_context.hpp>
#include <coil/platform_sdl3/sdl_window_system.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>
#include <coil/render_software/software_render_backend.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <agent_access/agent_access.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace {

void writeToStderr(std::string_view text) noexcept {
    // A failed write to stderr cannot be reported anywhere, so its result is deliberately unused.
    static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
}

/// Prints "widget_gallery: <Code>[: <message>]" to stderr. Cannot throw, so nothing escapes main.
void reportError(const coil::Error& error) noexcept {
    writeToStderr("widget_gallery: ");
    writeToStderr(coil::foundation::toString(error.code()));
    if (!error.message().empty()) {
        writeToStderr(": ");
        writeToStderr(error.message());
    }
    writeToStderr("\n");
}

using coil::foundation::Expected;

/// The window's GL context and an OpenGL renderer drawing straight into its default framebuffer,
/// shown by swapping buffers (ADR-0020 decision 5).
class GlRendering final : public widget_gallery::WindowRendering {
public:
    GlRendering(std::unique_ptr<coil::platform_sdl3::SdlGlContext> context,
                std::unique_ptr<coil::render_opengl::OpenGlRenderBackend> renderer)
        : m_context{std::move(context)}
        , m_renderer{std::move(renderer)} {}

    [[nodiscard]] coil::render::RenderBackend& renderer() override { return *m_renderer; }

    [[nodiscard]] std::optional<coil::core::DirectPresentation> presentation() override {
        return coil::core::DirectPresentation{
            .createTarget =
                [renderer = m_renderer.get()](const coil::render::RenderTargetDesc& desc) {
                    return renderer->createFramebufferTarget(
                        desc, coil::render_opengl::FramebufferBinding{.framebuffer = 0});
                },
            .frameDone = [context = m_context.get()] { return context->swapBuffers(); }};
    }

private:
    /// Declared first so that the renderer, which needs it current, is destroyed before it.
    std::unique_ptr<coil::platform_sdl3::SdlGlContext> m_context;
    std::unique_ptr<coil::render_opengl::OpenGlRenderBackend> m_renderer;
};

/// Draws with the software renderer and shows captures (`--software`).
class SoftwareRendering final : public widget_gallery::WindowRendering {
public:
    explicit SoftwareRendering(const coil::render::FontRasterizer& glyphs)
        : m_renderer{glyphs} {}

    [[nodiscard]] coil::render::RenderBackend& renderer() override { return m_renderer; }

    [[nodiscard]] std::optional<coil::core::DirectPresentation> presentation() override {
        return std::nullopt;
    }

private:
    coil::render_software::SoftwareRenderBackend m_renderer;
};

/// Whether the command line asks for the software renderer.
bool wantsSoftware(std::span<char* const> args) {
    return std::ranges::any_of(
        args.subspan(1), [](const char* arg) { return std::string_view{arg} == "--software"; });
}

} // namespace

/// Composition root (ADR-0004): the only place that chooses SDL3, FreeType and the renderer:
/// OpenGL by default, the software renderer with `--software`.
int main(int argc, char** argv) {
    const bool software =
        wantsSoftware(std::span<char* const>{argv, static_cast<std::size_t>(argc)});
    auto windows = coil::platform_sdl3::createSdlWindowSystem({.openGl = !software});
    if (!windows) {
        reportError(windows.error());
        return 1;
    }
    auto input = coil::platform_sdl3::inputSourceOf(**windows);
    if (!input) {
        reportError(input.error());
        return 1;
    }
    auto text = coil::text_freetype::createFreeTypeTextEngine();
    if (!text) {
        reportError(text.error());
        return 1;
    }
    auto font = (*text)->loadFont(coil::text_freetype::defaultFontData());
    if (!font) {
        reportError(font.error());
        return 1;
    }
    // Other scripts, symbols and emoji, as far as the system has fonts for them.
    coil::text_freetype::useSystemFallbacks(**text);
    (*text)->setPngDecoder(coil::image_spng::decodePng);
    const coil::render::FontRasterizer& glyphs = **text;
    coil::platform::WindowSystem& system = **windows;
    const widget_gallery::RenderingFactory rendering = [software, &glyphs,
                                                        &system](coil::platform::WindowId window)
        -> Expected<std::unique_ptr<widget_gallery::WindowRendering>> {
        if (software) {
            return std::make_unique<SoftwareRendering>(glyphs);
        }
        Expected<std::unique_ptr<coil::platform_sdl3::SdlGlContext>> context =
            coil::platform_sdl3::createGlContext(system, window);
        if (!context) {
            return std::unexpected{context.error()};
        }
        Expected<std::unique_ptr<coil::render_opengl::OpenGlRenderBackend>> renderer =
            coil::render_opengl::OpenGlRenderBackend::create(
                &coil::platform_sdl3::SdlGlContext::procAddress, &glyphs);
        if (!renderer) {
            return std::unexpected{renderer.error()};
        }
        return std::make_unique<GlRendering>(std::move(*context), std::move(*renderer));
    };
    auto clipboard = coil::platform_sdl3::clipboardOf(system);
    if (!clipboard) {
        reportError(clipboard.error());
        return 1;
    }
    const coil::platform::SystemClock clock;
    // Agents' access (ADR-0016): off unless --mcp asks for it.
    const auto agentOptions =
        agent_access::fromArguments(std::span<char* const>{argv, static_cast<std::size_t>(argc)});
    if (!agentOptions) {
        reportError(agentOptions.error());
        return 1;
    }
    std::unique_ptr<agent_access::AgentAccess> agent;
    if (*agentOptions) {
        auto started = agent_access::AgentAccess::start(**agentOptions, "widget_gallery", system,
                                                        input->get(), std::cerr);
        if (!started) {
            reportError(started.error());
            return 1;
        }
        agent = std::move(*started);
    }
    return widget_gallery::runWidgetGallery(
        widget_gallery::AppServices{.windows = &system,
                                    .input = agent ? &agent->input() : &input->get(),
                                    .clipboard = &clipboard->get(),
                                    .shaper = text->get(),
                                    .font = *font,
                                    .clock = &clock,
                                    .automation = agent ? &agent->automation() : nullptr},
        rendering);
}
