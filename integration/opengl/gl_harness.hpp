#pragma once
// A hidden SDL window with a GL 4.1 Core context, and a render_opengl renderer that owns one, for
// the GPU tests.
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/platform_sdl3/sdl_gl_context.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>
#include <coil/tasks/async_result.hpp>

#include <bit>
#include <memory>
#include <optional>

namespace gpu_tests {

/// A hidden 64 x 64 window, its current GL context and a renderer for it. Members go in reverse:
/// the renderer, then the context, then the window system.
class GlHarness {
public:
    /// Fails if SDL or the GL context cannot be set up (a GPU test then fails; it never skips).
    /// `glyphs` (may be null: no text) must outlive the harness.
    [[nodiscard]] static coil::Expected<std::unique_ptr<GlHarness>>
    create(const coil::render::FontRasterizer* glyphs = nullptr);

    [[nodiscard]] coil::render_opengl::OpenGlRenderBackend& renderer() { return *m_renderer; }

    /// GL entry point `name`, typed as `Function`; null if absent.
    template <typename Function>
    [[nodiscard]] static Function glFunction(const char* name) {
        return std::bit_cast<Function>(coil::platform_sdl3::SdlGlContext::procAddress(name));
    }

    std::unique_ptr<coil::platform::WindowSystem> windows;
    /// The hidden window, with `context` current.
    coil::platform::WindowId window;
    std::unique_ptr<coil::platform_sdl3::SdlGlContext> context;

private:
    std::unique_ptr<coil::render_opengl::OpenGlRenderBackend> m_renderer;
};

/// A RenderBackend that owns its GL context: the contract suite's backends are self-contained.
class GlRenderBackend final : public coil::render::RenderBackend {
public:
    explicit GlRenderBackend(std::unique_ptr<GlHarness> harness)
        : m_harness{std::move(harness)} {}

    [[nodiscard]] coil::Expected<coil::render::RenderTargetId>
    createTarget(const coil::render::RenderTargetDesc& desc) override {
        return m_harness->renderer().createTarget(desc);
    }

    [[nodiscard]] coil::Expected<void> destroyTarget(coil::render::RenderTargetId id) override {
        return m_harness->renderer().destroyTarget(id);
    }

    [[nodiscard]] coil::Expected<void>
    resizeTarget(coil::render::RenderTargetId id,
                 const coil::render::RenderTargetDesc& desc) override {
        return m_harness->renderer().resizeTarget(id, desc);
    }

    [[nodiscard]] coil::Expected<void> submit(coil::render::RenderTargetId id,
                                              const coil::render::DrawList& frame) override {
        return m_harness->renderer().submit(id, frame);
    }

    [[nodiscard]] coil::Expected<void> present(coil::render::RenderTargetId id) override {
        return m_harness->renderer().present(id);
    }

    [[nodiscard]] coil::tasks::AsyncResult<coil::render::CapturedFrame>
    capture(coil::render::RenderTargetId id, std::optional<coil::Rect> region) override {
        return m_harness->renderer().capture(id, region);
    }

private:
    std::unique_ptr<GlHarness> m_harness;
};

} // namespace gpu_tests
