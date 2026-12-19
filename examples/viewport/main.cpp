#include "grid_renderer.hpp"
#include "orbit_camera.hpp"
#include "viewport_app.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/image_spng/png.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/system_clock.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/platform_sdl3/sdl_gl_context.hpp>
#include <coil/platform_sdl3/sdl_window_system.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <agent_access/agent_access.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <iostream>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>

namespace {

using coil::foundation::Expected;

void writeToStderr(std::string_view text) noexcept {
    // A failed write to stderr cannot be reported anywhere, so its result is deliberately unused.
    static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
}

/// Prints an event log line to stdout. Cannot throw.
void printLine(std::string_view line, std::FILE* to) noexcept {
    // A failed write to the console cannot be reported anywhere, so its results are deliberately
    // unused.
    static_cast<void>(std::fwrite(line.data(), 1, line.size(), to));
    static_cast<void>(std::fputc('\n', to));
    static_cast<void>(std::fflush(to));
}

void printLogLine(std::string_view line) noexcept {
    printLine(line, stdout);
}

/// With --mcp-stdio, standard output carries only the agent's messages.
void printLogLineToStderr(std::string_view line) noexcept {
    printLine(line, stderr);
}

/// Prints "viewport: <Code>[: <message>]" to stderr. Cannot throw, so nothing escapes main.
void reportError(const coil::Error& error) noexcept {
    writeToStderr("viewport: ");
    writeToStderr(coil::foundation::toString(error.code()));
    if (!error.message().empty()) {
        writeToStderr(": ");
        writeToStderr(error.message());
    }
    writeToStderr("\n");
}

/// Draws the grid into the OpenGL renderer's surface through the surface's own framebuffer.
class GlScene final : public viewport_demo::SceneRenderer {
public:
    GlScene(const coil::render_opengl::OpenGlRenderBackend& renderer,
            std::unique_ptr<viewport_demo::GridRenderer> grid)
        : m_renderer{&renderer}
        , m_grid{std::move(grid)} {}

    [[nodiscard]] Expected<void> draw(coil::render::SurfaceId surface,
                                      const viewport_demo::OrbitCamera& camera,
                                      coil::foundation::Size view) override {
        const Expected<coil::render_opengl::GlSurface> target = m_renderer->glSurface(surface);
        if (!target) {
            return std::unexpected{target.error()};
        }
        return m_grid->draw(*target, camera, view);
    }

private:
    const coil::render_opengl::OpenGlRenderBackend* m_renderer;
    std::unique_ptr<viewport_demo::GridRenderer> m_grid;
};

/// The window's GL context, an OpenGL renderer drawing straight into its default framebuffer
/// (shown by swapping buffers) and the grid drawn into the viewport's surface.
class GlRendering final : public viewport_demo::WindowRendering {
public:
    GlRendering(std::unique_ptr<coil::platform_sdl3::SdlGlContext> context,
                std::unique_ptr<coil::render_opengl::OpenGlRenderBackend> renderer,
                std::unique_ptr<viewport_demo::GridRenderer> grid)
        : m_context{std::move(context)}
        , m_renderer{std::move(renderer)}
        , m_scene{*m_renderer, std::move(grid)} {}

    [[nodiscard]] coil::render::RenderBackend& renderer() override { return *m_renderer; }

    [[nodiscard]] std::optional<coil::core::DirectPresentation> presentation() override {
        return coil::core::DirectPresentation{
            .createTarget =
                [renderer = m_renderer.get()](const coil::render::RenderTargetDesc& desc) {
                    return renderer->createFramebufferTarget(
                        desc, coil::render_opengl::FramebufferBinding{.framebuffer = 0});
                },
            .frameDone = [context = m_context.get()] { return context->swapBuffers(); },
            .makeCurrent = [context = m_context.get()] { return context->makeCurrent(); }};
    }

    [[nodiscard]] viewport_demo::SceneRenderer& scene() override { return m_scene; }

    [[nodiscard]] Expected<void> makeCurrent() override { return m_context->makeCurrent(); }

private:
    /// Declared first so that everything needing it current is destroyed before it.
    std::unique_ptr<coil::platform_sdl3::SdlGlContext> m_context;
    std::unique_ptr<coil::render_opengl::OpenGlRenderBackend> m_renderer;
    GlScene m_scene;
};

} // namespace

/// Composition root (ADR-0004): the only place that chooses SDL3, OpenGL, FreeType and libspng.
/// Usage: viewport [content folder] [--mcp [--mcp-tier=…] [--mcp-port=…]]
int main(int argc, char** argv) {
    // The folder given on the command line (the first argument that is not an option), else the
    // sample content shipped with the example.
    const std::span<char* const> arguments{argv, static_cast<std::size_t>(argc)};
    const auto options = arguments | std::views::drop(1);
    const auto folder = std::ranges::find_if(
        options, [](const char* text) { return !std::string_view{text}.starts_with("--"); });
    const std::string_view root = folder == options.end()
                                      ? std::string_view{COIL_VIEWPORT_CONTENT_DIR}
                                      : std::string_view{*folder};
    const Expected<viewport_demo::ContentSetup> content = viewport_demo::loadContentSetup(
        root, COIL_VIEWPORT_ASSETS_DIR, &coil::image_spng::loadPngFile);
    if (!content) {
        reportError(content.error());
        return 1;
    }
    auto windows = coil::platform_sdl3::createSdlWindowSystem({.openGl = true});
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
    const viewport_demo::RenderingFactory rendering = [&glyphs,
                                                       &system](coil::platform::WindowId window)
        -> Expected<std::unique_ptr<viewport_demo::WindowRendering>> {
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
        Expected<std::unique_ptr<viewport_demo::GridRenderer>> grid =
            viewport_demo::GridRenderer::create(&coil::platform_sdl3::SdlGlContext::procAddress);
        if (!grid) {
            return std::unexpected{grid.error()};
        }
        return std::make_unique<GlRendering>(std::move(*context), std::move(*renderer),
                                             std::move(*grid));
    };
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
        auto started = agent_access::AgentAccess::start(**agentOptions, "viewport", system,
                                                        input->get(), std::cerr);
        if (!started) {
            reportError(started.error());
            return 1;
        }
        agent = std::move(*started);
    }
    coil::platform::InputSource& agentOrUser = agent ? agent->input() : input->get();
    coil::automation::AutomationService* const automation = agent ? &agent->automation() : nullptr;
    return viewport_demo::runViewportDemo(
        system, agentOrUser, rendering, **text, *font, clock, *content,
        agent_access::takesStandardOutput(*agentOptions) ? &printLogLineToStderr : &printLogLine,
        automation);
}
