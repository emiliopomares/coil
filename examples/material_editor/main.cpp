#include "material_editor_app.hpp"

#include <coil/automation/automation_service.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/image_spng/png.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/system_clock.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/platform_sdl3/sdl_gl_context.hpp>
#include <coil/platform_sdl3/sdl_window_system.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>
#include <coil/render_software/software_render_backend.hpp>
#include <coil/tasks/thread_pool.hpp>
#include <coil/tasks/ui_task_queue.hpp>
#include <coil/text_freetype/freetype_text_engine.hpp>

#include <agent_access/agent_access.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace {

void writeToStderr(std::string_view text) noexcept {
    // A failed write to stderr cannot be reported anywhere, so its result is deliberately unused.
    static_cast<void>(std::fwrite(text.data(), 1, text.size(), stderr));
}

/// Prints "material_editor: <Code>[: <message>]" to stderr. Cannot throw, so nothing escapes main.
void reportError(const coil::Error& error) noexcept {
    writeToStderr("material_editor: ");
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
class GlRendering final : public material_editor::WindowRendering {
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
class SoftwareRendering final : public material_editor::WindowRendering {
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

/// Whether the command line has `option`.
bool asksFor(std::span<char* const> args, std::string_view option) {
    return std::ranges::any_of(
        args.subspan(1), [option](const char* arg) { return std::string_view{arg} == option; });
}

Expected<std::string> readText(const std::string& path) {
    const std::ifstream file{path, std::ios::binary};
    std::ostringstream text;
    if (!file || !(text << file.rdbuf())) {
        return coil::foundation::makeUnexpected(coil::foundation::ErrorCode::NotFound,
                                                "the file cannot be read");
    }
    return text.str();
}

/// Writes beside the file first, so that one that cannot be finished leaves the old one alone.
Expected<void> writeText(const std::string& path, const std::string& text) {
    const std::string draft = path + ".tmp";
    std::ofstream file{draft, std::ios::binary | std::ios::trunc};
    file << text;
    file.close();
    std::error_code failure;
    if (file) {
        std::filesystem::rename(draft, path, failure);
    }
    if (!file || failure) {
        return coil::foundation::makeUnexpected(coil::foundation::ErrorCode::Unavailable,
                                                "the file cannot be written");
    }
    return {};
}

} // namespace

/// Composition root (ADR-0004): the only place that chooses SDL3, FreeType and the renderer:
/// OpenGL by default, the software renderer with `--software`. `--window-menus` puts the menus in
/// the window on platforms that have a menu bar too.
int main(int argc, char** argv) {
    const std::span<char* const> args{argv, static_cast<std::size_t>(argc)};
    const bool software = asksFor(args, "--software");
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
    const material_editor::RenderingFactory rendering = [software, &glyphs,
                                                         &system](coil::platform::WindowId window)
        -> Expected<std::unique_ptr<material_editor::WindowRendering>> {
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
    // Both are there on a desktop that has them; without, the editor does with less or its own.
    auto dialogs = coil::platform_sdl3::fileDialogsOf(system);
    auto menuBar = coil::platform_sdl3::menuBarOf(system);
    const coil::platform::SystemClock clock;
    coil::tasks::UiTaskQueue ui{[&system] { system.wake(); }};
    // Declared after what its tasks use, so that it waits for them first.
    coil::tasks::ThreadPool background{1};
    // Agents' access (ADR-0016): off unless --mcp asks for it.
    const auto agentOptions =
        agent_access::fromArguments(std::span<char* const>{argv, static_cast<std::size_t>(argc)});
    if (!agentOptions) {
        reportError(agentOptions.error());
        return 1;
    }
    std::unique_ptr<agent_access::AgentAccess> agent;
    if (*agentOptions) {
        auto started = agent_access::AgentAccess::start(**agentOptions, "material_editor", system,
                                                        input->get(), std::cerr);
        if (!started) {
            reportError(started.error());
            return 1;
        }
        agent = std::move(*started);
    }
    // With --mcp-stdio, standard output carries only the agent's messages.
    std::ostream& appLog = agent_access::takesStandardOutput(*agentOptions) ? std::cerr : std::cout;
    coil::platform::InputSource& agentOrUser = agent ? agent->input() : input->get();
    coil::automation::AutomationService* const automation = agent ? &agent->automation() : nullptr;
    const material_editor::AppServices services{
        .windows = &system,
        .input = &agentOrUser,
        .shaper = text->get(),
        .font = *font,
        .clock = &clock,
        .log = &appLog,
        .loadImage = [](const std::string& path) -> Expected<coil::Image> {
            return coil::image_spng::loadPngFile(std::filesystem::path{path});
        },
        .files = {.read = readText,
                  .write = writeText,
                  .writeImage =
                      [](const std::string& path, const coil::Image& image) {
                          return coil::image_spng::savePngFile(std::filesystem::path{path}, image);
                      }},
        .ui = &ui,
        .background = &background,
        .assets = COIL_MATERIAL_EDITOR_ASSETS_DIR,
        .dialogs = dialogs ? &dialogs->get() : nullptr,
        .menuBar = menuBar && !asksFor(args, "--window-menus") ? &menuBar->get() : nullptr,
        .automation = automation};
    return material_editor::runMaterialEditor(services, rendering);
}
