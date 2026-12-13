#include "glyph_atlas.hpp"
#include "shaders.hpp"
#include "shape_batch.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/render_backend.hpp>
#include <coil/render/surface.hpp>
#include <coil/render_opengl/gl_api.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>
#include <coil/tasks/async_result.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace coil::render_opengl {

namespace {

using gl::GLenum;
using gl::GlFunctions;
using gl::GLint;
using gl::GLsizei;
using gl::GLuint;
using render::RenderTargetDesc;
using render::RenderTargetId;

std::unexpected<Error> unknownTarget(RenderTargetId id) {
    return makeUnexpected(ErrorCode::NotFound,
                          std::format("no render target with id {}", id.value));
}

std::unexpected<Error> invalidDesc() {
    return makeUnexpected(ErrorCode::InvalidArgument,
                          "render target size must be finite and >= 0, and scale finite and > 0");
}

bool isValid(const RenderTargetDesc& desc) {
    return std::isfinite(desc.size.width) && std::isfinite(desc.size.height) &&
           desc.size.width >= 0.0F && desc.size.height >= 0.0F && std::isfinite(desc.scale) &&
           desc.scale > 0.0F;
}

/// The target's pixel size, ceil(size * scale) as for render_software and windows.
struct PixelSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    [[nodiscard]] bool isEmpty() const noexcept { return width == 0 || height == 0; }
};

PixelSize pixelSizeOf(const RenderTargetDesc& desc) {
    return PixelSize{.width = static_cast<std::uint32_t>(std::ceil(desc.size.width * desc.scale)),
                     .height =
                         static_cast<std::uint32_t>(std::ceil(desc.size.height * desc.scale))};
}

/// Saves the GL state the backend changes and restores it when destroyed (ADR-0020 decision 4), so
/// the renderer can draw between a host's passes.
class StateGuard {
public:
    explicit StateGuard(const GlFunctions& gl)
        : m_gl{&gl} {
        gl.getIntegerv(gl::kGlCurrentProgram, &m_program);
        gl.getIntegerv(gl::kGlVertexArrayBinding, &m_vertexArray);
        gl.getIntegerv(gl::kGlArrayBufferBinding, &m_arrayBuffer);
        gl.getIntegerv(gl::kGlDrawFramebufferBinding, &m_drawFramebuffer);
        gl.getIntegerv(gl::kGlReadFramebufferBinding, &m_readFramebuffer);
        gl.getIntegerv(gl::kGlActiveTexture, &m_activeTexture);
        gl.activeTexture(gl::kGlTexture1);
        gl.getIntegerv(gl::kGlTextureBinding2d, &m_texture1);
        gl.activeTexture(gl::kGlTexture0);
        gl.getIntegerv(gl::kGlTextureBinding2d, &m_texture);
        gl.getIntegerv(gl::kGlViewport, m_viewport.data());
        gl.getIntegerv(gl::kGlBlendSrcRgb, &m_blendSrcRgb);
        gl.getIntegerv(gl::kGlBlendDstRgb, &m_blendDstRgb);
        gl.getIntegerv(gl::kGlBlendSrcAlpha, &m_blendSrcAlpha);
        gl.getIntegerv(gl::kGlBlendDstAlpha, &m_blendDstAlpha);
        gl.getIntegerv(gl::kGlBlendEquationRgb, &m_blendEquationRgb);
        gl.getIntegerv(gl::kGlBlendEquationAlpha, &m_blendEquationAlpha);
        gl.getIntegerv(gl::kGlPackAlignment, &m_packAlignment);
        gl.getIntegerv(gl::kGlUnpackAlignment, &m_unpackAlignment);
        std::ranges::transform(kCapabilities, m_enabled.begin(), [&gl](GLenum capability) {
            return SavedCapability{.capability = capability,
                                   .enabled = gl.isEnabled(capability) != 0};
        });
    }

    StateGuard(const StateGuard&) = delete;
    StateGuard& operator=(const StateGuard&) = delete;
    StateGuard(StateGuard&&) = delete;
    StateGuard& operator=(StateGuard&&) = delete;

    ~StateGuard() {
        const GlFunctions& gl = *m_gl;
        gl.useProgram(static_cast<GLuint>(m_program));
        gl.bindVertexArray(static_cast<GLuint>(m_vertexArray));
        gl.bindBuffer(gl::kGlArrayBuffer, static_cast<GLuint>(m_arrayBuffer));
        gl.bindFramebuffer(gl::kGlDrawFramebuffer, static_cast<GLuint>(m_drawFramebuffer));
        gl.bindFramebuffer(gl::kGlReadFramebuffer, static_cast<GLuint>(m_readFramebuffer));
        gl.activeTexture(gl::kGlTexture1);
        gl.bindTexture(gl::kGlTexture2d, static_cast<GLuint>(m_texture1));
        gl.activeTexture(gl::kGlTexture0);
        gl.bindTexture(gl::kGlTexture2d, static_cast<GLuint>(m_texture));
        gl.activeTexture(static_cast<GLenum>(m_activeTexture));
        gl.viewport(std::get<0>(m_viewport), std::get<1>(m_viewport), std::get<2>(m_viewport),
                    std::get<3>(m_viewport));
        gl.blendFuncSeparate(static_cast<GLenum>(m_blendSrcRgb), static_cast<GLenum>(m_blendDstRgb),
                             static_cast<GLenum>(m_blendSrcAlpha),
                             static_cast<GLenum>(m_blendDstAlpha));
        gl.blendEquationSeparate(static_cast<GLenum>(m_blendEquationRgb),
                                 static_cast<GLenum>(m_blendEquationAlpha));
        gl.pixelStorei(gl::kGlPackAlignment, m_packAlignment);
        gl.pixelStorei(gl::kGlUnpackAlignment, m_unpackAlignment);
        for (const SavedCapability& saved : m_enabled) {
            if (saved.enabled) {
                gl.enable(saved.capability);
            } else {
                gl.disable(saved.capability);
            }
        }
    }

private:
    static constexpr std::array<GLenum, 6> kCapabilities{gl::kGlBlend,     gl::kGlScissorTest,
                                                         gl::kGlDepthTest, gl::kGlStencilTest,
                                                         gl::kGlCullFace,  gl::kGlFramebufferSrgb};

    const GlFunctions* m_gl;
    GLint m_program = 0;
    GLint m_vertexArray = 0;
    GLint m_arrayBuffer = 0;
    GLint m_drawFramebuffer = 0;
    GLint m_readFramebuffer = 0;
    GLint m_activeTexture = 0;
    GLint m_texture = 0;
    GLint m_texture1 = 0;
    std::array<GLint, 4> m_viewport{};
    GLint m_blendSrcRgb = 0;
    GLint m_blendDstRgb = 0;
    GLint m_blendSrcAlpha = 0;
    GLint m_blendDstAlpha = 0;
    GLint m_blendEquationRgb = 0;
    GLint m_blendEquationAlpha = 0;
    GLint m_packAlignment = 4;
    GLint m_unpackAlignment = 4;

    struct SavedCapability {
        GLenum capability = 0;
        bool enabled = false;
    };

    std::array<SavedCapability, kCapabilities.size()> m_enabled{};
};

/// Fails with Internal if GL has recorded an error, naming `what`; clears every recorded error.
Expected<void> checkGl(const GlFunctions& gl, std::string_view what) {
    GLenum first = gl.getError();
    if (first == gl::kGlNoError) {
        return {};
    }
    for (GLenum more = gl.getError(); more != gl::kGlNoError; more = gl.getError()) {
    }
    return makeUnexpected(ErrorCode::Internal,
                          std::format("GL error 0x{:04X} during {}", first, what));
}

/// The glyph atlas's side: 2048 x 2048 one-byte texels (4 MiB), room for thousands of UI glyphs.
constexpr std::uint32_t kAtlasSize = 2048;

/// One colour buffer an owned target draws into or shows.
struct Surface {
    GLuint texture = 0;
    GLuint framebuffer = 0;
};

struct Target {
    RenderTargetDesc desc;
    PixelSize size;
    /// Owned targets: back (index `back`) and front surfaces. Empty for a framebuffer target.
    std::array<Surface, 2> surfaces{};
    std::size_t back = 0;
    bool owned = true;
    /// A framebuffer target's framebuffer.
    GLuint framebuffer = 0;

    [[nodiscard]] GLuint drawFramebuffer() const {
        return owned ? surfaces.at(back).framebuffer : framebuffer;
    }

    [[nodiscard]] GLuint shownFramebuffer() const {
        return owned ? surfaces.at(1 - back).framebuffer : framebuffer;
    }
};

} // namespace

struct OpenGlRenderBackend::Impl {
    Impl(GlFunctions functions, const render::FontRasterizer* glyphRasterizer)
        : gl{functions}
        , glyphs{glyphRasterizer} {}

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    ~Impl() {
        for (auto& [id, target] : targets) {
            releaseSurfaces(target);
        }
        for (auto& [id, surface] : gpuSurfaces) {
            releaseGpuSurface(surface);
        }
        gl.deleteTextures(1, &atlasTexture);
        gl.deleteBuffers(1, &instanceBuffer);
        gl.deleteBuffers(1, &cornerBuffer);
        gl.deleteVertexArrays(1, &vertexArray);
        gl.deleteProgram(program);
        gl.deleteTextures(1, &paintTexture);
        gl.deleteBuffers(1, &meshBuffer);
        gl.deleteVertexArrays(1, &meshVertexArray);
        gl.deleteProgram(meshProgram);
    }

    /// Builds the shape program and its vertex array (ADR-0020 decision 7).
    Expected<void> initialize() {
        GLint major = 0;
        GLint minor = 0;
        gl.getIntegerv(gl::kGlMajorVersion, &major);
        gl.getIntegerv(gl::kGlMinorVersion, &minor);
        if (major < 4 || (major == 4 && minor < 1)) {
            return makeUnexpected(
                ErrorCode::Unavailable,
                std::format("GL 4.1 or later needed, the context is {}.{}", major, minor));
        }
        const StateGuard guard{gl};
        const Expected<GLuint> linked =
            gl::linkProgram(gl, detail::kShapeVertexShader,
                            detail::withPaintFunctions(detail::kShapeFragmentShader));
        if (!linked) {
            return std::unexpected{linked.error()};
        }
        program = *linked;
        targetSizeLocation = gl.getUniformLocation(program, "targetSize");
        atlasLocation = gl.getUniformLocation(program, "atlas");
        surfaceLocation = gl.getUniformLocation(program, "surface");
        paintsLocation = gl.getUniformLocation(program, "paints");
        scaleLocation = gl.getUniformLocation(program, "scale");
        const Expected<GLuint> mesh = gl::linkProgram(
            gl, detail::kMeshVertexShader, detail::withPaintFunctions(detail::kMeshFragmentShader));
        if (!mesh) {
            return std::unexpected{mesh.error()};
        }
        meshProgram = *mesh;
        meshTargetSizeLocation = gl.getUniformLocation(meshProgram, "targetSize");
        meshPaintsLocation = gl.getUniformLocation(meshProgram, "paints");
        meshScaleLocation = gl.getUniformLocation(meshProgram, "scale");

        // Gradients, one row each, read texel by texel (SPEC-0054 rule 7).
        gl.genTextures(1, &paintTexture);
        gl.activeTexture(gl::kGlTexture1);
        gl.bindTexture(gl::kGlTexture2d, paintTexture);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureMinFilter, gl::kGlNearest);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureMagFilter, gl::kGlNearest);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureWrapS, gl::kGlClampToEdge);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureWrapT, gl::kGlClampToEdge);

        // The glyph atlas: one channel, texel for pixel, never filtered (SPEC-0033 rule 5).
        gl.genTextures(1, &atlasTexture);
        gl.activeTexture(gl::kGlTexture0);
        gl.bindTexture(gl::kGlTexture2d, atlasTexture);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureMinFilter, gl::kGlNearest);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureMagFilter, gl::kGlNearest);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureWrapS, gl::kGlClampToEdge);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureWrapT, gl::kGlClampToEdge);
        gl.texImage2D(gl::kGlTexture2d, 0, static_cast<GLint>(gl::kGlR8),
                      static_cast<GLsizei>(atlas.size()), static_cast<GLsizei>(atlas.size()), 0,
                      gl::kGlRed, gl::kGlUnsignedByte, nullptr);

        gl.genVertexArrays(1, &vertexArray);
        gl.bindVertexArray(vertexArray);
        // A unit quad as a triangle strip; each instance places it over its pixels.
        constexpr std::array<float, 8> kCorners{0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.0F};
        gl.genBuffers(1, &cornerBuffer);
        gl.bindBuffer(gl::kGlArrayBuffer, cornerBuffer);
        gl.bufferData(gl::kGlArrayBuffer, sizeof(kCorners), kCorners.data(), gl::kGlStaticDraw);
        gl.enableVertexAttribArray(0);
        gl.vertexAttribPointer(0, 2, gl::kGlFloat, 0, 0, nullptr);

        gl.genBuffers(1, &instanceBuffer);
        gl.bindBuffer(gl::kGlArrayBuffer, instanceBuffer);
        constexpr GLuint kVec4s = sizeof(detail::ShapeInstance) / (4 * sizeof(float));
        for (GLuint field = 0; field < kVec4s; ++field) {
            const GLuint location = field + 1;
            gl.enableVertexAttribArray(location);
            // GL takes buffer offsets as pointers (glVertexAttribPointer's legacy signature).
            const std::uintptr_t offset = std::uintptr_t{field} * 4 * sizeof(float);
            gl.vertexAttribPointer(location, 4, gl::kGlFloat, 0,
                                   static_cast<GLsizei>(sizeof(detail::ShapeInstance)),
                                   std::bit_cast<const void*>(offset));
            gl.vertexAttribDivisor(location, 1);
        }

        // Mesh corners: three vec4 per corner, no instancing.
        gl.genVertexArrays(1, &meshVertexArray);
        gl.bindVertexArray(meshVertexArray);
        gl.genBuffers(1, &meshBuffer);
        gl.bindBuffer(gl::kGlArrayBuffer, meshBuffer);
        constexpr GLuint kCornerVec4s = sizeof(detail::MeshCorner) / (4 * sizeof(float));
        for (GLuint field = 0; field < kCornerVec4s; ++field) {
            gl.enableVertexAttribArray(field);
            const std::uintptr_t offset = std::uintptr_t{field} * 4 * sizeof(float);
            gl.vertexAttribPointer(field, 4, gl::kGlFloat, 0,
                                   static_cast<GLsizei>(sizeof(detail::MeshCorner)),
                                   std::bit_cast<const void*>(offset));
        }
        gl.bindVertexArray(0);
        return checkGl(gl, "renderer setup");
    }

    /// Allocates an owned target's two surfaces at its pixel size (none for an empty size).
    Expected<void> allocateSurfaces(Target& target) const {
        if (target.size.isEmpty()) {
            return {};
        }
        for (Surface& surface : target.surfaces) {
            gl.genTextures(1, &surface.texture);
            gl.bindTexture(gl::kGlTexture2d, surface.texture);
            gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureMinFilter, gl::kGlNearest);
            gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureMagFilter, gl::kGlNearest);
            gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureWrapS, gl::kGlClampToEdge);
            gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureWrapT, gl::kGlClampToEdge);
            // Half floats: premultiplied colour keeps its precision at low alpha, so captures
            // match render_software, which blends in floats (ADR-0020 decision 7).
            gl.texImage2D(gl::kGlTexture2d, 0, static_cast<GLint>(gl::kGlRgba16f),
                          static_cast<GLsizei>(target.size.width),
                          static_cast<GLsizei>(target.size.height), 0, gl::kGlRgba, gl::kGlFloat,
                          nullptr);
            gl.genFramebuffers(1, &surface.framebuffer);
            gl.bindFramebuffer(gl::kGlFramebuffer, surface.framebuffer);
            gl.framebufferTexture2D(gl::kGlFramebuffer, gl::kGlColorAttachment0, gl::kGlTexture2d,
                                    surface.texture, 0);
            if (gl.checkFramebufferStatus(gl::kGlFramebuffer) != gl::kGlFramebufferComplete) {
                releaseSurfaces(target);
                return makeUnexpected(ErrorCode::Internal, "render target framebuffer incomplete");
            }
            // Transparent until the first present (RenderBackend::capture).
            gl.viewport(0, 0, static_cast<GLsizei>(target.size.width),
                        static_cast<GLsizei>(target.size.height));
            gl.disable(gl::kGlScissorTest);
            gl.clearColor(0.0F, 0.0F, 0.0F, 0.0F);
            gl.clear(gl::kGlColorBufferBit);
        }
        return checkGl(gl, "render target allocation");
    }

    void releaseSurfaces(Target& target) const {
        for (Surface& surface : target.surfaces) {
            if (surface.framebuffer != 0) {
                gl.deleteFramebuffers(1, &surface.framebuffer);
            }
            if (surface.texture != 0) {
                gl.deleteTextures(1, &surface.texture);
            }
            surface = Surface{};
        }
    }

    /// Gives `surface` a texture and framebuffer of its size, cleared to transparent (none when
    /// empty).
    Expected<void> allocateGpuSurface(GlSurface& surface) const {
        if (surface.width == 0 || surface.height == 0) {
            return {};
        }
        const StateGuard guard{gl};
        gl.genTextures(1, &surface.texture);
        gl.activeTexture(gl::kGlTexture0);
        gl.bindTexture(gl::kGlTexture2d, surface.texture);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureMinFilter, gl::kGlNearest);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureMagFilter, gl::kGlNearest);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureWrapS, gl::kGlClampToEdge);
        gl.texParameteri(gl::kGlTexture2d, gl::kGlTextureWrapT, gl::kGlClampToEdge);
        gl.texImage2D(gl::kGlTexture2d, 0, static_cast<GLint>(gl::kGlRgba8),
                      static_cast<GLsizei>(surface.width), static_cast<GLsizei>(surface.height), 0,
                      gl::kGlRgba, gl::kGlUnsignedByte, nullptr);
        gl.genFramebuffers(1, &surface.framebuffer);
        gl.bindFramebuffer(gl::kGlFramebuffer, surface.framebuffer);
        gl.framebufferTexture2D(gl::kGlFramebuffer, gl::kGlColorAttachment0, gl::kGlTexture2d,
                                surface.texture, 0);
        if (gl.checkFramebufferStatus(gl::kGlFramebuffer) != gl::kGlFramebufferComplete) {
            releaseGpuSurface(surface);
            return makeUnexpected(ErrorCode::Internal, "surface framebuffer incomplete");
        }
        gl.viewport(0, 0, static_cast<GLsizei>(surface.width),
                    static_cast<GLsizei>(surface.height));
        gl.disable(gl::kGlScissorTest);
        gl.clearColor(0.0F, 0.0F, 0.0F, 0.0F);
        gl.clear(gl::kGlColorBufferBit);
        return checkGl(gl, "surface allocation");
    }

    /// Copies `image` (row 0 on top, already the surface's size) into `surface`'s texture, whose
    /// row 0 is at the bottom.
    [[nodiscard]] Expected<void> uploadToSurface(const GlSurface& surface,
                                                 const Image& image) const {
        if (surface.texture == 0) {
            return {}; // an empty surface has no pixels
        }
        std::vector<Pixel> flipped;
        flipped.reserve(image.pixels().size());
        const auto width = static_cast<std::ptrdiff_t>(image.width());
        for (std::uint32_t row = image.height(); row-- > 0;) {
            const auto first =
                std::next(image.pixels().begin(), static_cast<std::ptrdiff_t>(row) * width);
            flipped.insert(flipped.end(), first, std::next(first, width));
        }
        const StateGuard guard{gl};
        gl.bindTexture(gl::kGlTexture2d, surface.texture);
        gl.pixelStorei(gl::kGlUnpackAlignment, 1);
        gl.texSubImage2D(gl::kGlTexture2d, 0, 0, 0, static_cast<GLsizei>(surface.width),
                         static_cast<GLsizei>(surface.height), gl::kGlRgba, gl::kGlUnsignedByte,
                         flipped.data());
        return checkGl(gl, "surface upload");
    }

    /// Deletes `surface`'s GL objects; its size is kept.
    void releaseGpuSurface(GlSurface& surface) const {
        if (surface.framebuffer != 0) {
            gl.deleteFramebuffers(1, &surface.framebuffer);
        }
        if (surface.texture != 0) {
            gl.deleteTextures(1, &surface.texture);
        }
        surface.framebuffer = 0;
        surface.texture = 0;
    }

    /// The surfaces as the shape builder sees them.
    [[nodiscard]] detail::SurfaceTextures surfaceTextures() const {
        detail::SurfaceTextures textures;
        for (const auto& [id, surface] : gpuSurfaces) {
            textures.emplace(
                id, detail::SurfaceTexture{.texture = surface.texture,
                                           .size = render::SurfaceSize{.width = surface.width,
                                                                       .height = surface.height}});
        }
        return textures;
    }

    Expected<RenderTargetId> addTarget(Target target) {
        const StateGuard guard{gl};
        if (target.owned) {
            if (Expected<void> allocated = allocateSurfaces(target); !allocated) {
                return std::unexpected{allocated.error()};
            }
        }
        const RenderTargetId id{.value = nextId++};
        targets.emplace(id.value, target);
        return id;
    }

    /// The frame's instances, placing its glyphs; a full atlas is cleared and the frame built once
    /// more. Unavailable if the frame's glyphs alone do not fit.
    [[nodiscard]] Expected<detail::ShapeFrame> build(const Target& target,
                                                     const render::DrawList& frame) {
        const detail::GlyphSource source{.rasterizer = glyphs, .atlas = &atlas};
        const detail::SurfaceTextures textures = surfaceTextures();
        for (int attempt = 0; attempt < 2; ++attempt) {
            Expected<std::optional<detail::ShapeFrame>> built = detail::buildFrame(
                frame, target.desc.scale, target.size.width, target.size.height, source, textures);
            if (!built) {
                return std::unexpected{built.error()};
            }
            if (built->has_value()) {
                return std::move(**built);
            }
            atlas.clear();
        }
        return makeUnexpected(ErrorCode::Unavailable,
                              "the frame's glyphs do not fit in the glyph atlas");
    }

    /// The frame's gradient table into the paint texture, on texture unit 1.
    void uploadPaints(const detail::ShapeFrame& frame) const {
        if (frame.paintRows == 0) {
            return;
        }
        gl.activeTexture(gl::kGlTexture1);
        gl.bindTexture(gl::kGlTexture2d, paintTexture);
        gl.texImage2D(gl::kGlTexture2d, 0, static_cast<GLint>(gl::kGlRgba32f),
                      static_cast<GLsizei>(frame.paintWidth), static_cast<GLsizei>(frame.paintRows),
                      0, gl::kGlRgba, gl::kGlFloat, frame.paints.data());
        gl.activeTexture(gl::kGlTexture0);
    }

    /// Copies newly packed glyph coverage into the atlas texture.
    void uploadGlyphs() {
        gl.activeTexture(gl::kGlTexture0);
        gl.bindTexture(gl::kGlTexture2d, atlasTexture);
        gl.pixelStorei(gl::kGlUnpackAlignment, 1);
        for (const detail::AtlasUpload& upload : atlas.takeUploads()) {
            gl.texSubImage2D(gl::kGlTexture2d, 0, static_cast<GLint>(upload.x),
                             static_cast<GLint>(upload.y), static_cast<GLsizei>(upload.width),
                             static_cast<GLsizei>(upload.height), gl::kGlRed, gl::kGlUnsignedByte,
                             upload.coverage.data());
        }
    }

    [[nodiscard]] Expected<void> draw(const Target& target, const render::DrawList& frame) {
        if (target.size.isEmpty()) {
            return {};
        }
        Expected<detail::ShapeFrame> built = build(target, frame);
        if (!built) {
            return std::unexpected{built.error()};
        }
        const std::vector<detail::ShapeInstance>& shapes = built->instances;
        const StateGuard guard{gl};
        uploadGlyphs();
        gl.bindFramebuffer(gl::kGlFramebuffer, target.drawFramebuffer());
        gl.viewport(0, 0, static_cast<GLsizei>(target.size.width),
                    static_cast<GLsizei>(target.size.height));
        for (const GLenum capability : {gl::kGlScissorTest, gl::kGlDepthTest, gl::kGlStencilTest,
                                        gl::kGlCullFace, gl::kGlFramebufferSrgb}) {
            gl.disable(capability);
        }
        gl.clearColor(0.0F, 0.0F, 0.0F, 0.0F);
        gl.clear(gl::kGlColorBufferBit);
        if (!shapes.empty()) {
            // Premultiplied source-over, as render_software blends (SPEC-0021 rule 5).
            gl.enable(gl::kGlBlend);
            gl.blendEquationSeparate(gl::kGlFuncAdd, gl::kGlFuncAdd);
            gl.blendFuncSeparate(gl::kGlOne, gl::kGlOneMinusSrcAlpha, gl::kGlOne,
                                 gl::kGlOneMinusSrcAlpha);
            uploadPaints(*built);
            const auto width = static_cast<float>(target.size.width);
            const auto height = static_cast<float>(target.size.height);
            if (!built->corners.empty()) {
                gl.useProgram(meshProgram);
                gl.uniform2f(meshTargetSizeLocation, width, height);
                gl.uniform1i(meshPaintsLocation, 1);
                gl.uniform1f(meshScaleLocation, target.desc.scale);
                gl.bindVertexArray(meshVertexArray);
                gl.bindBuffer(gl::kGlArrayBuffer, meshBuffer);
                gl.bufferData(
                    gl::kGlArrayBuffer,
                    static_cast<gl::GLsizeiptr>(built->corners.size() * sizeof(detail::MeshCorner)),
                    built->corners.data(), gl::kGlStreamDraw);
            }
            gl.useProgram(program);
            gl.uniform2f(targetSizeLocation, width, height);
            // Both samplers read texture unit 0: the atlas, or a surface while one is drawn.
            gl.uniform1i(atlasLocation, 0);
            gl.uniform1i(surfaceLocation, 0);
            gl.uniform1i(paintsLocation, 1);
            gl.uniform1f(scaleLocation, target.desc.scale);
            gl.bindVertexArray(vertexArray);
            gl.bindBuffer(gl::kGlArrayBuffer, instanceBuffer);
            gl.bufferData(
                gl::kGlArrayBuffer,
                static_cast<gl::GLsizeiptr>(shapes.size() * sizeof(detail::ShapeInstance)),
                shapes.data(), gl::kGlStreamDraw);
            drawInstances(shapes);
        }
        return checkGl(gl, "submit");
    }

    /// Draws `shapes` (already in the instance buffer) in order: runs of shapes in one call each,
    /// each surface in its own call with its texture bound in place of the atlas, and each run of
    /// meshes in one call of the mesh program.
    void drawInstances(const std::vector<detail::ShapeInstance>& shapes) const {
        const auto kindOf = [&shapes](std::size_t index) { return shapes.at(index).params.at(0); };
        constexpr auto kSurface = static_cast<float>(detail::ShapeKind::Surface);
        constexpr auto kMesh = static_cast<float>(detail::ShapeKind::Mesh);
        std::size_t first = 0;
        while (first < shapes.size()) {
            if (kindOf(first) == kMesh) {
                const auto firstCorner = static_cast<GLint>(shapes.at(first).params.at(1));
                GLsizei corners = 0;
                std::size_t end = first;
                for (; end < shapes.size() && kindOf(end) == kMesh; ++end) {
                    corners += static_cast<GLsizei>(shapes.at(end).params.at(2));
                }
                gl.useProgram(meshProgram);
                gl.bindVertexArray(meshVertexArray);
                gl.drawArraysInstanced(gl::kGlTriangles, firstCorner, corners, 1);
                gl.useProgram(program);
                gl.bindVertexArray(vertexArray);
                gl.bindBuffer(gl::kGlArrayBuffer, instanceBuffer);
                first = end;
                continue;
            }
            const bool surface = kindOf(first) == kSurface;
            std::size_t end = first + 1;
            if (!surface) {
                while (end < shapes.size() && kindOf(end) != kSurface && kindOf(end) != kMesh) {
                    ++end;
                }
            }
            gl.activeTexture(gl::kGlTexture0);
            gl.bindTexture(gl::kGlTexture2d,
                           surface ? static_cast<GLuint>(shapes.at(first).params.at(1))
                                   : atlasTexture);
            pointInstances(first);
            gl.drawArraysInstanced(gl::kGlTriangleStrip, 0, 4, static_cast<GLsizei>(end - first));
            first = end;
        }
    }

    /// Points the instance attributes at instance `first` of the bound instance buffer (GL 4.1
    /// has no base instance).
    void pointInstances(std::size_t first) const {
        constexpr GLuint kVec4s = sizeof(detail::ShapeInstance) / (4 * sizeof(float));
        for (GLuint field = 0; field < kVec4s; ++field) {
            // GL takes buffer offsets as pointers (glVertexAttribPointer's legacy signature).
            const std::uintptr_t offset = (first * sizeof(detail::ShapeInstance)) +
                                          (std::uintptr_t{field} * 4 * sizeof(float));
            gl.vertexAttribPointer(field + 1, 4, gl::kGlFloat, 0,
                                   static_cast<GLsizei>(sizeof(detail::ShapeInstance)),
                                   std::bit_cast<const void*>(offset));
        }
    }

    /// The shown pixels of `rect`, top row first, in straight alpha.
    [[nodiscard]] Image readBack(const Target& target, render::PixelRect rect) const {
        Image image{rect.width, rect.height};
        if (rect.width == 0 || rect.height == 0 || target.size.isEmpty()) {
            return image;
        }
        const StateGuard guard{gl};
        std::vector<std::array<float, 4>> rows(static_cast<std::size_t>(rect.width) * rect.height);
        gl.bindFramebuffer(gl::kGlReadFramebuffer, target.shownFramebuffer());
        gl.pixelStorei(gl::kGlPackAlignment, 1);
        // GL's rows go up from the bottom; the region's top row is target height - y - height.
        gl.readPixels(static_cast<GLint>(rect.x),
                      static_cast<GLint>(target.size.height - rect.y - rect.height),
                      static_cast<GLsizei>(rect.width), static_cast<GLsizei>(rect.height),
                      gl::kGlRgba, gl::kGlFloat, rows.data());
        auto out = image.pixels().begin();
        for (std::uint32_t row = rect.height; row-- > 0;) {
            for (std::uint32_t column = 0; column < rect.width; ++column) {
                *out++ = straight(rows.at((static_cast<std::size_t>(row) * rect.width) + column));
            }
        }
        return image;
    }

    /// Premultiplied to straight 8-bit, as render_software converts (rounded to nearest); no
    /// alpha is all zeros.
    static Pixel straight(const std::array<float, 4>& pixel) {
        const float alpha = pixel.at(3);
        if (!(alpha > 0.0F)) {
            return Pixel{};
        }
        const auto toByte = [](float value) {
            return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
        };
        return Pixel{.r = toByte(pixel.at(0) / alpha),
                     .g = toByte(pixel.at(1) / alpha),
                     .b = toByte(pixel.at(2) / alpha),
                     .a = toByte(alpha)};
    }

    GlFunctions gl;
    const render::FontRasterizer* glyphs;
    GLuint program = 0;
    GLint targetSizeLocation = -1;
    GLint atlasLocation = -1;
    GLint surfaceLocation = -1;
    GLint paintsLocation = -1;
    GLint scaleLocation = -1;
    GLuint meshProgram = 0;
    GLint meshTargetSizeLocation = -1;
    GLint meshPaintsLocation = -1;
    GLint meshScaleLocation = -1;
    GLuint meshVertexArray = 0;
    GLuint meshBuffer = 0;
    GLuint paintTexture = 0;
    detail::GlyphAtlas atlas{kAtlasSize};
    GLuint atlasTexture = 0;
    GLuint vertexArray = 0;
    GLuint cornerBuffer = 0;
    GLuint instanceBuffer = 0;
    std::unordered_map<std::uint64_t, Target> targets;
    std::uint64_t nextId = 1;
    std::unordered_map<std::uint64_t, GlSurface> gpuSurfaces;
    std::uint64_t nextSurface = 1;
};

Expected<std::unique_ptr<OpenGlRenderBackend>>
OpenGlRenderBackend::create(const GetProcAddress& getProcAddress,
                            const render::FontRasterizer* glyphs) {
    Expected<GlFunctions> gl = gl::loadGlFunctions(getProcAddress);
    if (!gl) {
        return std::unexpected{gl.error()};
    }
    auto impl = std::make_unique<Impl>(*gl, glyphs);
    if (Expected<void> ready = impl->initialize(); !ready) {
        return std::unexpected{ready.error()};
    }
    return std::make_unique<OpenGlRenderBackend>(std::move(impl));
}

OpenGlRenderBackend::OpenGlRenderBackend(std::unique_ptr<Impl> impl) noexcept
    : m_impl{std::move(impl)} {}

OpenGlRenderBackend::~OpenGlRenderBackend() = default;

Expected<RenderTargetId> OpenGlRenderBackend::createFramebufferTarget(const RenderTargetDesc& desc,
                                                                      FramebufferBinding binding) {
    if (!isValid(desc)) {
        return invalidDesc();
    }
    return m_impl->addTarget(Target{.desc = desc,
                                    .size = pixelSizeOf(desc),
                                    .owned = false,
                                    .framebuffer = binding.framebuffer});
}

Expected<RenderTargetId> OpenGlRenderBackend::createTarget(const RenderTargetDesc& desc) {
    if (!isValid(desc)) {
        return invalidDesc();
    }
    return m_impl->addTarget(Target{.desc = desc, .size = pixelSizeOf(desc)});
}

Expected<void> OpenGlRenderBackend::destroyTarget(RenderTargetId id) {
    const auto target = m_impl->targets.find(id.value);
    if (target == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    m_impl->releaseSurfaces(target->second);
    m_impl->targets.erase(target);
    return {};
}

Expected<void> OpenGlRenderBackend::resizeTarget(RenderTargetId id, const RenderTargetDesc& desc) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    if (!isValid(desc)) {
        return invalidDesc();
    }
    Target& target = found->second;
    target.desc = desc;
    target.size = pixelSizeOf(desc);
    if (!target.owned) {
        return {};
    }
    // A resized target starts transparent again, like render_software's.
    const StateGuard guard{m_impl->gl};
    m_impl->releaseSurfaces(target);
    target.back = 0;
    return m_impl->allocateSurfaces(target);
}

Expected<void> OpenGlRenderBackend::submit(RenderTargetId id, const render::DrawList& frame) {
    const auto target = m_impl->targets.find(id.value);
    if (target == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    if (m_impl->glyphs == nullptr) {
        // As render_software (SPEC-0033 rule 8): refuse text up front, before drawing anything.
        const bool hasText =
            std::ranges::any_of(frame.commands(), [](const render::DrawCommand& command) {
                return std::holds_alternative<render::DrawGlyphRun>(command);
            });
        if (hasText) {
            return makeUnexpected(ErrorCode::Unavailable,
                                  "this renderer has no FontRasterizer for glyph runs");
        }
    }
    return m_impl->draw(target->second, frame);
}

Expected<void> OpenGlRenderBackend::present(RenderTargetId id) {
    const auto found = m_impl->targets.find(id.value);
    if (found == m_impl->targets.end()) {
        return unknownTarget(id);
    }
    Target& target = found->second;
    if (target.owned) {
        target.back = 1 - target.back;
    }
    m_impl->gl.flush();
    return {};
}

tasks::AsyncResult<render::CapturedFrame> OpenGlRenderBackend::capture(RenderTargetId id,
                                                                       std::optional<Rect> region) {
    using Result = tasks::AsyncResult<render::CapturedFrame>;
    const auto target = m_impl->targets.find(id.value);
    if (target == m_impl->targets.end()) {
        return Result::failed(unknownTarget(id).error());
    }
    const Expected<render::PixelRect> pixels = render::captureRect(target->second.desc, region);
    if (!pixels) {
        return Result::failed(pixels.error());
    }
    Image image = m_impl->readBack(target->second, *pixels);
    if (Expected<void> read = checkGl(m_impl->gl, "capture"); !read) {
        return Result::failed(read.error());
    }
    return Result::ready(
        render::CapturedFrame{.image = std::move(image), .scale = target->second.desc.scale});
}

namespace {

std::unexpected<Error> unknownSurface(render::SurfaceId id) {
    return makeUnexpected(ErrorCode::NotFound, std::format("surface {}", id.value));
}

} // namespace

Expected<render::SurfaceId> OpenGlRenderBackend::createSurface(render::SurfaceSize size) {
    GlSurface surface{.width = size.width, .height = size.height};
    if (Expected<void> allocated = m_impl->allocateGpuSurface(surface); !allocated) {
        return std::unexpected{allocated.error()};
    }
    const render::SurfaceId id{.value = m_impl->nextSurface++};
    m_impl->gpuSurfaces.emplace(id.value, surface);
    return id;
}

Expected<void> OpenGlRenderBackend::resizeSurface(render::SurfaceId id, render::SurfaceSize size) {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    GlSurface& surface = found->second;
    m_impl->releaseGpuSurface(surface);
    surface.width = size.width;
    surface.height = size.height;
    if (Expected<void> allocated = m_impl->allocateGpuSurface(surface); !allocated) {
        surface = GlSurface{}; // stays known, empty
        return allocated;
    }
    return {};
}

Expected<void> OpenGlRenderBackend::destroySurface(render::SurfaceId id) {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    m_impl->releaseGpuSurface(found->second);
    m_impl->gpuSurfaces.erase(found);
    return {};
}

Expected<void> OpenGlRenderBackend::writeSurface(render::SurfaceId id, const Image& image) {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    const GlSurface& surface = found->second;
    if (image.width() != surface.width || image.height() != surface.height) {
        return makeUnexpected(ErrorCode::InvalidArgument,
                              std::format("surface {} is {}x{}, the image {}x{}", id.value,
                                          surface.width, surface.height, image.width(),
                                          image.height()));
    }
    return m_impl->uploadToSurface(surface, image);
}

Expected<GlSurface> OpenGlRenderBackend::glSurface(render::SurfaceId id) const {
    const auto found = m_impl->gpuSurfaces.find(id.value);
    if (found == m_impl->gpuSurfaces.end()) {
        return unknownSurface(id);
    }
    if (found->second.texture == 0) {
        return GlSurface{};
    }
    return found->second;
}

} // namespace coil::render_opengl
