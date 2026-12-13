#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/tasks/async_result.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace coil::render_opengl {

/// A GL entry point as a loader returns it (for example SDL_GL_GetProcAddress); nullptr if absent.
using GlProc = void (*)();
/// Looks up GL entry point `name` in the current context.
using GetProcAddress = std::function<GlProc(const char* name)>;

/// A framebuffer the caller owns, which a target draws into (ADR-0020 decision 3). 0 is the
/// default framebuffer of the current context, for example a window's back buffer.
struct FramebufferBinding {
    std::uint32_t framebuffer = 0;
};

/// A GPU surface's GL objects (ADR-0020 slice 5). The application binds `framebuffer` and draws
/// into its `width` x `height` RGBA8 `texture` as GL does (row 0 at the bottom), writing
/// straight-alpha sRGB values; DrawSurface shows them. All 0 for an empty surface. Valid until
/// the surface is resized or destroyed.
struct GlSurface {
    std::uint32_t framebuffer = 0;
    std::uint32_t texture = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    friend constexpr bool operator==(GlSurface, GlSurface) = default;
};

/// OpenGL 4.1 Core renderer (ADR-0020). It never creates a context, a window or a swap chain:
/// every call, construction and destruction included, needs its context current on the UI thread.
/// It saves and restores the GL state it changes, so it can draw between a host's passes.
class OpenGlRenderBackend final : public render::RenderBackend {
public:
    struct Impl;

    /// A renderer for the context current now, loading GL through `getProcAddress`. Fails with
    /// Unavailable if an entry point is missing or the context is older than GL 4.1, and with
    /// Internal if its shaders do not build. Precondition: `glyphs` (may be null: no text) outlives
    /// the renderer.
    [[nodiscard]] static Expected<std::unique_ptr<OpenGlRenderBackend>>
    create(const GetProcAddress& getProcAddress, const render::FontRasterizer* glyphs = nullptr);

    /// For create() only.
    explicit OpenGlRenderBackend(std::unique_ptr<Impl> impl) noexcept;
    ~OpenGlRenderBackend() override;
    OpenGlRenderBackend(const OpenGlRenderBackend&) = delete;
    OpenGlRenderBackend& operator=(const OpenGlRenderBackend&) = delete;
    OpenGlRenderBackend(OpenGlRenderBackend&&) = delete;
    OpenGlRenderBackend& operator=(OpenGlRenderBackend&&) = delete;

    /// A target drawing into `binding`, whose pixel size the caller keeps equal to the target's
    /// (resizeTarget after a resize). present() flushes but never swaps; capture() reads the
    /// framebuffer's current contents. Same errors as createTarget.
    [[nodiscard]] Expected<render::RenderTargetId>
    createFramebufferTarget(const render::RenderTargetDesc& desc, FramebufferBinding binding);

    /// An offscreen target with its own back and front textures.
    [[nodiscard]] Expected<render::RenderTargetId>
    createTarget(const render::RenderTargetDesc& desc) override;
    [[nodiscard]] Expected<void> destroyTarget(render::RenderTargetId id) override;
    [[nodiscard]] Expected<void> resizeTarget(render::RenderTargetId id,
                                              const render::RenderTargetDesc& desc) override;
    /// Clears the target to transparent and draws `frame`. Fails with Unavailable for glyph runs
    /// without a FontRasterizer or that overflow the glyph atlas, with the rasterizer's errors, and
    /// with Internal if GL reports an error.
    [[nodiscard]] Expected<void> submit(render::RenderTargetId id,
                                        const render::DrawList& frame) override;
    [[nodiscard]] Expected<void> present(render::RenderTargetId id) override;
    /// Read back at once with glReadPixels (ADR-0020 decision 3).
    [[nodiscard]] tasks::AsyncResult<render::CapturedFrame>
    capture(render::RenderTargetId id, std::optional<Rect> region) override;

    /// A surface is an RGBA8 texture with a framebuffer; see GlSurface. Fails with Internal if GL
    /// reports an error.
    [[nodiscard]] Expected<render::SurfaceId> createSurface(render::SurfaceSize size) override;
    [[nodiscard]] Expected<void> resizeSurface(render::SurfaceId id,
                                               render::SurfaceSize size) override;
    [[nodiscard]] Expected<void> destroySurface(render::SurfaceId id) override;
    [[nodiscard]] Expected<void> writeSurface(render::SurfaceId id, const Image& image) override;
    /// Surface `id`'s GL objects, for the application to draw into. NotFound for an unknown id.
    [[nodiscard]] Expected<GlSurface> glSurface(render::SurfaceId id) const;

private:
    std::unique_ptr<Impl> m_impl;
};

} // namespace coil::render_opengl
