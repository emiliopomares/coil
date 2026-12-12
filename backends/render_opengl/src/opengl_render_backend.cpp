#include "gl_api.hpp"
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

using detail::GLenum;
using detail::GlFunctions;
using detail::GLint;
using detail::GLsizei;
using detail::GLuint;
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
        gl.getIntegerv(detail::kGlCurrentProgram, &m_program);
        gl.getIntegerv(detail::kGlVertexArrayBinding, &m_vertexArray);
        gl.getIntegerv(detail::kGlArrayBufferBinding, &m_arrayBuffer);
        gl.getIntegerv(detail::kGlDrawFramebufferBinding, &m_drawFramebuffer);
        gl.getIntegerv(detail::kGlReadFramebufferBinding, &m_readFramebuffer);
        gl.getIntegerv(detail::kGlActiveTexture, &m_activeTexture);
        gl.activeTexture(detail::kGlTexture0);
        gl.getIntegerv(detail::kGlTextureBinding2d, &m_texture);
        gl.getIntegerv(detail::kGlViewport, m_viewport.data());
        gl.getIntegerv(detail::kGlBlendSrcRgb, &m_blendSrcRgb);
        gl.getIntegerv(detail::kGlBlendDstRgb, &m_blendDstRgb);
        gl.getIntegerv(detail::kGlBlendSrcAlpha, &m_blendSrcAlpha);
        gl.getIntegerv(detail::kGlBlendDstAlpha, &m_blendDstAlpha);
        gl.getIntegerv(detail::kGlBlendEquationRgb, &m_blendEquationRgb);
        gl.getIntegerv(detail::kGlBlendEquationAlpha, &m_blendEquationAlpha);
        gl.getIntegerv(detail::kGlPackAlignment, &m_packAlignment);
        gl.getIntegerv(detail::kGlUnpackAlignment, &m_unpackAlignment);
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
        gl.bindBuffer(detail::kGlArrayBuffer, static_cast<GLuint>(m_arrayBuffer));
        gl.bindFramebuffer(detail::kGlDrawFramebuffer, static_cast<GLuint>(m_drawFramebuffer));
        gl.bindFramebuffer(detail::kGlReadFramebuffer, static_cast<GLuint>(m_readFramebuffer));
        gl.activeTexture(detail::kGlTexture0);
        gl.bindTexture(detail::kGlTexture2d, static_cast<GLuint>(m_texture));
        gl.activeTexture(static_cast<GLenum>(m_activeTexture));
        gl.viewport(std::get<0>(m_viewport), std::get<1>(m_viewport), std::get<2>(m_viewport),
                    std::get<3>(m_viewport));
        gl.blendFuncSeparate(static_cast<GLenum>(m_blendSrcRgb), static_cast<GLenum>(m_blendDstRgb),
                             static_cast<GLenum>(m_blendSrcAlpha),
                             static_cast<GLenum>(m_blendDstAlpha));
        gl.blendEquationSeparate(static_cast<GLenum>(m_blendEquationRgb),
                                 static_cast<GLenum>(m_blendEquationAlpha));
        gl.pixelStorei(detail::kGlPackAlignment, m_packAlignment);
        gl.pixelStorei(detail::kGlUnpackAlignment, m_unpackAlignment);
        for (const SavedCapability& saved : m_enabled) {
            if (saved.enabled) {
                gl.enable(saved.capability);
            } else {
                gl.disable(saved.capability);
            }
        }
    }

private:
    static constexpr std::array<GLenum, 6> kCapabilities{
        detail::kGlBlend,       detail::kGlScissorTest, detail::kGlDepthTest,
        detail::kGlStencilTest, detail::kGlCullFace,    detail::kGlFramebufferSrgb};

    const GlFunctions* m_gl;
    GLint m_program = 0;
    GLint m_vertexArray = 0;
    GLint m_arrayBuffer = 0;
    GLint m_drawFramebuffer = 0;
    GLint m_readFramebuffer = 0;
    GLint m_activeTexture = 0;
    GLint m_texture = 0;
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
    if (first == detail::kGlNoError) {
        return {};
    }
    for (GLenum more = gl.getError(); more != detail::kGlNoError; more = gl.getError()) {
    }
    return makeUnexpected(ErrorCode::Internal,
                          std::format("GL error 0x{:04X} during {}", first, what));
}

/// A GL info log up to its terminating NUL.
std::string_view withoutNul(const std::string& log) {
    const std::string_view text{log};
    return text.substr(0, text.find('\0'));
}

/// Builds the shader of `type` from `source`; Internal with its log on failure.
Expected<GLuint> compileShader(const GlFunctions& gl, GLenum type, std::string_view source) {
    const GLuint shader = gl.createShader(type);
    const char* text = source.data();
    const auto length = static_cast<GLint>(source.size());
    gl.shaderSource(shader, 1, &text, &length);
    gl.compileShader(shader);
    GLint compiled = 0;
    gl.getShaderiv(shader, detail::kGlCompileStatus, &compiled);
    if (compiled == 0) {
        GLint logLength = 0;
        gl.getShaderiv(shader, detail::kGlInfoLogLength, &logLength);
        std::string log(static_cast<std::size_t>(std::max(logLength, 1)), '\0');
        gl.getShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
        gl.deleteShader(shader);
        return makeUnexpected(ErrorCode::Internal,
                              std::format("shader does not compile: {}", withoutNul(log)));
    }
    return shader;
}

Expected<GLuint> linkProgram(const GlFunctions& gl, std::string_view vertexSource,
                             std::string_view fragmentSource) {
    const Expected<GLuint> vertex = compileShader(gl, detail::kGlVertexShader, vertexSource);
    if (!vertex) {
        return vertex;
    }
    const Expected<GLuint> fragment = compileShader(gl, detail::kGlFragmentShader, fragmentSource);
    if (!fragment) {
        gl.deleteShader(*vertex);
        return fragment;
    }
    const GLuint program = gl.createProgram();
    gl.attachShader(program, *vertex);
    gl.attachShader(program, *fragment);
    gl.linkProgram(program);
    gl.deleteShader(*vertex);
    gl.deleteShader(*fragment);
    GLint linked = 0;
    gl.getProgramiv(program, detail::kGlLinkStatus, &linked);
    if (linked == 0) {
        GLint logLength = 0;
        gl.getProgramiv(program, detail::kGlInfoLogLength, &logLength);
        std::string log(static_cast<std::size_t>(std::max(logLength, 1)), '\0');
        gl.getProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        gl.deleteProgram(program);
        return makeUnexpected(ErrorCode::Internal,
                              std::format("shader program does not link: {}", withoutNul(log)));
    }
    return program;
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
    }

    /// Builds the shape program and its vertex array (ADR-0020 decision 7).
    Expected<void> initialize() {
        GLint major = 0;
        GLint minor = 0;
        gl.getIntegerv(detail::kGlMajorVersion, &major);
        gl.getIntegerv(detail::kGlMinorVersion, &minor);
        if (major < 4 || (major == 4 && minor < 1)) {
            return makeUnexpected(
                ErrorCode::Unavailable,
                std::format("GL 4.1 or later needed, the context is {}.{}", major, minor));
        }
        const StateGuard guard{gl};
        const Expected<GLuint> linked =
            linkProgram(gl, detail::kShapeVertexShader, detail::kShapeFragmentShader);
        if (!linked) {
            return std::unexpected{linked.error()};
        }
        program = *linked;
        targetSizeLocation = gl.getUniformLocation(program, "targetSize");
        atlasLocation = gl.getUniformLocation(program, "atlas");
        surfaceLocation = gl.getUniformLocation(program, "surface");

        // The glyph atlas: one channel, texel for pixel, never filtered (SPEC-0033 rule 5).
        gl.genTextures(1, &atlasTexture);
        gl.activeTexture(detail::kGlTexture0);
        gl.bindTexture(detail::kGlTexture2d, atlasTexture);
        gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureMinFilter, detail::kGlNearest);
        gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureMagFilter, detail::kGlNearest);
        gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureWrapS, detail::kGlClampToEdge);
        gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureWrapT, detail::kGlClampToEdge);
        gl.texImage2D(detail::kGlTexture2d, 0, static_cast<GLint>(detail::kGlR8),
                      static_cast<GLsizei>(atlas.size()), static_cast<GLsizei>(atlas.size()), 0,
                      detail::kGlRed, detail::kGlUnsignedByte, nullptr);

        gl.genVertexArrays(1, &vertexArray);
        gl.bindVertexArray(vertexArray);
        // A unit quad as a triangle strip; each instance places it over its pixels.
        constexpr std::array<float, 8> kCorners{0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.0F};
        gl.genBuffers(1, &cornerBuffer);
        gl.bindBuffer(detail::kGlArrayBuffer, cornerBuffer);
        gl.bufferData(detail::kGlArrayBuffer, sizeof(kCorners), kCorners.data(),
                      detail::kGlStaticDraw);
        gl.enableVertexAttribArray(0);
        gl.vertexAttribPointer(0, 2, detail::kGlFloat, 0, 0, nullptr);

        gl.genBuffers(1, &instanceBuffer);
        gl.bindBuffer(detail::kGlArrayBuffer, instanceBuffer);
        constexpr GLuint kVec4s = sizeof(detail::ShapeInstance) / (4 * sizeof(float));
        for (GLuint field = 0; field < kVec4s; ++field) {
            const GLuint location = field + 1;
            gl.enableVertexAttribArray(location);
            // GL takes buffer offsets as pointers (glVertexAttribPointer's legacy signature).
            const std::uintptr_t offset = std::uintptr_t{field} * 4 * sizeof(float);
            gl.vertexAttribPointer(location, 4, detail::kGlFloat, 0,
                                   static_cast<GLsizei>(sizeof(detail::ShapeInstance)),
                                   std::bit_cast<const void*>(offset));
            gl.vertexAttribDivisor(location, 1);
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
            gl.bindTexture(detail::kGlTexture2d, surface.texture);
            gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureMinFilter, detail::kGlNearest);
            gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureMagFilter, detail::kGlNearest);
            gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureWrapS, detail::kGlClampToEdge);
            gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureWrapT, detail::kGlClampToEdge);
            // Half floats: premultiplied colour keeps its precision at low alpha, so captures
            // match render_software, which blends in floats (ADR-0020 decision 7).
            gl.texImage2D(detail::kGlTexture2d, 0, static_cast<GLint>(detail::kGlRgba16f),
                          static_cast<GLsizei>(target.size.width),
                          static_cast<GLsizei>(target.size.height), 0, detail::kGlRgba,
                          detail::kGlFloat, nullptr);
            gl.genFramebuffers(1, &surface.framebuffer);
            gl.bindFramebuffer(detail::kGlFramebuffer, surface.framebuffer);
            gl.framebufferTexture2D(detail::kGlFramebuffer, detail::kGlColorAttachment0,
                                    detail::kGlTexture2d, surface.texture, 0);
            if (gl.checkFramebufferStatus(detail::kGlFramebuffer) !=
                detail::kGlFramebufferComplete) {
                releaseSurfaces(target);
                return makeUnexpected(ErrorCode::Internal, "render target framebuffer incomplete");
            }
            // Transparent until the first present (RenderBackend::capture).
            gl.viewport(0, 0, static_cast<GLsizei>(target.size.width),
                        static_cast<GLsizei>(target.size.height));
            gl.disable(detail::kGlScissorTest);
            gl.clearColor(0.0F, 0.0F, 0.0F, 0.0F);
            gl.clear(detail::kGlColorBufferBit);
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
        gl.activeTexture(detail::kGlTexture0);
        gl.bindTexture(detail::kGlTexture2d, surface.texture);
        gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureMinFilter, detail::kGlNearest);
        gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureMagFilter, detail::kGlNearest);
        gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureWrapS, detail::kGlClampToEdge);
        gl.texParameteri(detail::kGlTexture2d, detail::kGlTextureWrapT, detail::kGlClampToEdge);
        gl.texImage2D(detail::kGlTexture2d, 0, static_cast<GLint>(detail::kGlRgba8),
                      static_cast<GLsizei>(surface.width), static_cast<GLsizei>(surface.height), 0,
                      detail::kGlRgba, detail::kGlUnsignedByte, nullptr);
        gl.genFramebuffers(1, &surface.framebuffer);
        gl.bindFramebuffer(detail::kGlFramebuffer, surface.framebuffer);
        gl.framebufferTexture2D(detail::kGlFramebuffer, detail::kGlColorAttachment0,
                                detail::kGlTexture2d, surface.texture, 0);
        if (gl.checkFramebufferStatus(detail::kGlFramebuffer) != detail::kGlFramebufferComplete) {
            releaseGpuSurface(surface);
            return makeUnexpected(ErrorCode::Internal, "surface framebuffer incomplete");
        }
        gl.viewport(0, 0, static_cast<GLsizei>(surface.width),
                    static_cast<GLsizei>(surface.height));
        gl.disable(detail::kGlScissorTest);
        gl.clearColor(0.0F, 0.0F, 0.0F, 0.0F);
        gl.clear(detail::kGlColorBufferBit);
        return checkGl(gl, "surface allocation");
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
    [[nodiscard]] Expected<std::vector<detail::ShapeInstance>>
    build(const Target& target, const render::DrawList& frame) {
        const detail::GlyphSource source{.rasterizer = glyphs, .atlas = &atlas};
        const detail::SurfaceTextures textures = surfaceTextures();
        for (int attempt = 0; attempt < 2; ++attempt) {
            Expected<std::optional<std::vector<detail::ShapeInstance>>> built = detail::buildShapes(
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

    /// Copies newly packed glyph coverage into the atlas texture.
    void uploadGlyphs() {
        gl.activeTexture(detail::kGlTexture0);
        gl.bindTexture(detail::kGlTexture2d, atlasTexture);
        gl.pixelStorei(detail::kGlUnpackAlignment, 1);
        for (const detail::AtlasUpload& upload : atlas.takeUploads()) {
            gl.texSubImage2D(detail::kGlTexture2d, 0, static_cast<GLint>(upload.x),
                             static_cast<GLint>(upload.y), static_cast<GLsizei>(upload.width),
                             static_cast<GLsizei>(upload.height), detail::kGlRed,
                             detail::kGlUnsignedByte, upload.coverage.data());
        }
    }

    [[nodiscard]] Expected<void> draw(const Target& target, const render::DrawList& frame) {
        if (target.size.isEmpty()) {
            return {};
        }
        Expected<std::vector<detail::ShapeInstance>> built = build(target, frame);
        if (!built) {
            return std::unexpected{built.error()};
        }
        const std::vector<detail::ShapeInstance>& shapes = *built;
        const StateGuard guard{gl};
        uploadGlyphs();
        gl.bindFramebuffer(detail::kGlFramebuffer, target.drawFramebuffer());
        gl.viewport(0, 0, static_cast<GLsizei>(target.size.width),
                    static_cast<GLsizei>(target.size.height));
        for (const GLenum capability :
             {detail::kGlScissorTest, detail::kGlDepthTest, detail::kGlStencilTest,
              detail::kGlCullFace, detail::kGlFramebufferSrgb}) {
            gl.disable(capability);
        }
        gl.clearColor(0.0F, 0.0F, 0.0F, 0.0F);
        gl.clear(detail::kGlColorBufferBit);
        if (!shapes.empty()) {
            // Premultiplied source-over, as render_software blends (SPEC-0021 rule 5).
            gl.enable(detail::kGlBlend);
            gl.blendEquationSeparate(detail::kGlFuncAdd, detail::kGlFuncAdd);
            gl.blendFuncSeparate(detail::kGlOne, detail::kGlOneMinusSrcAlpha, detail::kGlOne,
                                 detail::kGlOneMinusSrcAlpha);
            gl.useProgram(program);
            gl.uniform2f(targetSizeLocation, static_cast<float>(target.size.width),
                         static_cast<float>(target.size.height));
            // Both samplers read texture unit 0: the atlas, or a surface while one is drawn.
            gl.uniform1i(atlasLocation, 0);
            gl.uniform1i(surfaceLocation, 0);
            gl.bindVertexArray(vertexArray);
            gl.bindBuffer(detail::kGlArrayBuffer, instanceBuffer);
            gl.bufferData(
                detail::kGlArrayBuffer,
                static_cast<detail::GLsizeiptr>(shapes.size() * sizeof(detail::ShapeInstance)),
                shapes.data(), detail::kGlStreamDraw);
            drawInstances(shapes);
        }
        return checkGl(gl, "submit");
    }

    /// Draws `shapes` (already in the instance buffer) in order: runs of shapes in one call each,
    /// and each surface in its own call with its texture bound in place of the atlas.
    void drawInstances(const std::vector<detail::ShapeInstance>& shapes) const {
        const auto isSurface = [](const detail::ShapeInstance& shape) {
            return shape.params.at(0) == static_cast<float>(detail::ShapeKind::Surface);
        };
        std::size_t first = 0;
        while (first < shapes.size()) {
            const bool surface = isSurface(shapes.at(first));
            std::size_t end = first + 1;
            if (!surface) {
                while (end < shapes.size() && !isSurface(shapes.at(end))) {
                    ++end;
                }
            }
            gl.activeTexture(detail::kGlTexture0);
            gl.bindTexture(detail::kGlTexture2d,
                           surface ? static_cast<GLuint>(shapes.at(first).params.at(1))
                                   : atlasTexture);
            pointInstances(first);
            gl.drawArraysInstanced(detail::kGlTriangleStrip, 0, 4,
                                   static_cast<GLsizei>(end - first));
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
            gl.vertexAttribPointer(field + 1, 4, detail::kGlFloat, 0,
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
        gl.bindFramebuffer(detail::kGlReadFramebuffer, target.shownFramebuffer());
        gl.pixelStorei(detail::kGlPackAlignment, 1);
        // GL's rows go up from the bottom; the region's top row is target height - y - height.
        gl.readPixels(static_cast<GLint>(rect.x),
                      static_cast<GLint>(target.size.height - rect.y - rect.height),
                      static_cast<GLsizei>(rect.width), static_cast<GLsizei>(rect.height),
                      detail::kGlRgba, detail::kGlFloat, rows.data());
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
    Expected<GlFunctions> gl = detail::loadGlFunctions(getProcAddress);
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
