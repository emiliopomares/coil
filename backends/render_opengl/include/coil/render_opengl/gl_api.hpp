#pragma once

// The part of OpenGL 4.1 Core that render_opengl uses (ADR-0020 decision 2): types and enum values
// as the GL specification fixes them, and a table of entry points filled through a GetProcAddress.
// Nothing here is global: every GL call goes through a GlFunctions its user owns. Public so that an
// application drawing into a GPU surface (e.g. a 3D viewport) can share it instead of carrying its
// own loader; it holds only what render_opengl and the examples need, not all of GL.

#include <coil/foundation/error.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace coil::render_opengl::gl {

using GLenum = std::uint32_t;
using GLboolean = std::uint8_t;
using GLbitfield = std::uint32_t;
using GLint = std::int32_t;
using GLuint = std::uint32_t;
using GLsizei = std::int32_t;
using GLfloat = float;
using GLchar = char;
using GLubyte = std::uint8_t;
using GLsizeiptr = std::ptrdiff_t;

// Every enum value below is from the OpenGL 4.1 Core specification.
inline constexpr GLenum kGlNoError = 0;
inline constexpr GLbitfield kGlColorBufferBit = 0x4000;
inline constexpr GLenum kGlTriangles = 0x0004;
inline constexpr GLenum kGlTriangleStrip = 0x0005;
inline constexpr GLenum kGlUnsignedByte = 0x1401;
inline constexpr GLenum kGlFloat = 0x1406;
inline constexpr GLenum kGlRed = 0x1903;
inline constexpr GLenum kGlRgba = 0x1908;
inline constexpr GLenum kGlR8 = 0x8229;
inline constexpr GLenum kGlRgba8 = 0x8058;
inline constexpr GLenum kGlRgba16f = 0x881A;
inline constexpr GLenum kGlRgba32f = 0x8814;
inline constexpr GLenum kGlTexture2d = 0x0DE1;
inline constexpr GLenum kGlTexture0 = 0x84C0;
inline constexpr GLenum kGlTexture1 = 0x84C1;
inline constexpr GLenum kGlTextureMagFilter = 0x2800;
inline constexpr GLenum kGlTextureMinFilter = 0x2801;
inline constexpr GLenum kGlTextureWrapS = 0x2802;
inline constexpr GLenum kGlTextureWrapT = 0x2803;
inline constexpr GLint kGlNearest = 0x2600;
inline constexpr GLint kGlClampToEdge = 0x812F;
inline constexpr GLenum kGlFramebuffer = 0x8D40;
inline constexpr GLenum kGlReadFramebuffer = 0x8CA8;
inline constexpr GLenum kGlDrawFramebuffer = 0x8CA9;
inline constexpr GLenum kGlColorAttachment0 = 0x8CE0;
inline constexpr GLenum kGlFramebufferComplete = 0x8CD5;
inline constexpr GLenum kGlArrayBuffer = 0x8892;
inline constexpr GLenum kGlStreamDraw = 0x88E0;
inline constexpr GLenum kGlStaticDraw = 0x88E4;
inline constexpr GLenum kGlVertexShader = 0x8B31;
inline constexpr GLenum kGlFragmentShader = 0x8B30;
inline constexpr GLenum kGlCompileStatus = 0x8B81;
inline constexpr GLenum kGlLinkStatus = 0x8B82;
inline constexpr GLenum kGlInfoLogLength = 0x8B84;
inline constexpr GLenum kGlBlend = 0x0BE2;
inline constexpr GLenum kGlScissorTest = 0x0C11;
inline constexpr GLenum kGlDepthTest = 0x0B71;
inline constexpr GLenum kGlStencilTest = 0x0B90;
inline constexpr GLenum kGlCullFace = 0x0B44;
inline constexpr GLenum kGlFramebufferSrgb = 0x8DB9;
inline constexpr GLenum kGlOne = 1;
inline constexpr GLenum kGlOneMinusSrcAlpha = 0x0303;
inline constexpr GLenum kGlFuncAdd = 0x8006;
inline constexpr GLenum kGlPackAlignment = 0x0D05;
inline constexpr GLenum kGlUnpackAlignment = 0x0CF5;
// State queries, for saving and restoring a host's state (ADR-0020 decision 4).
inline constexpr GLenum kGlViewport = 0x0BA2;
inline constexpr GLenum kGlCurrentProgram = 0x8B8D;
inline constexpr GLenum kGlVertexArrayBinding = 0x85B5;
inline constexpr GLenum kGlArrayBufferBinding = 0x8894;
inline constexpr GLenum kGlDrawFramebufferBinding = 0x8CA6;
inline constexpr GLenum kGlReadFramebufferBinding = 0x8CAA;
inline constexpr GLenum kGlActiveTexture = 0x84E0;
inline constexpr GLenum kGlTextureBinding2d = 0x8069;
inline constexpr GLenum kGlBlendSrcRgb = 0x80C9;
inline constexpr GLenum kGlBlendDstRgb = 0x80C8;
inline constexpr GLenum kGlBlendSrcAlpha = 0x80CB;
inline constexpr GLenum kGlBlendDstAlpha = 0x80CA;
inline constexpr GLenum kGlBlendEquationRgb = 0x8009;
inline constexpr GLenum kGlBlendEquationAlpha = 0x883D;
inline constexpr GLenum kGlMajorVersion = 0x821B;
inline constexpr GLenum kGlMinorVersion = 0x821C;
inline constexpr GLenum kGlPackAlignmentQuery = kGlPackAlignment;
inline constexpr GLenum kGlUnpackAlignmentQuery = kGlUnpackAlignment;

#if defined(_WIN32) && !defined(_WIN64)
#define COIL_GL_APIENTRY __stdcall
#else
#define COIL_GL_APIENTRY
#endif

/// The GL entry points render_opengl and its users call, each typed as the specification declares
/// it.
struct GlFunctions {
    GLenum(COIL_GL_APIENTRY* getError)() = nullptr;
    void(COIL_GL_APIENTRY* getIntegerv)(GLenum, GLint*) = nullptr;
    void(COIL_GL_APIENTRY* enable)(GLenum) = nullptr;
    void(COIL_GL_APIENTRY* disable)(GLenum) = nullptr;
    GLboolean(COIL_GL_APIENTRY* isEnabled)(GLenum) = nullptr;
    void(COIL_GL_APIENTRY* blendFuncSeparate)(GLenum, GLenum, GLenum, GLenum) = nullptr;
    void(COIL_GL_APIENTRY* blendEquationSeparate)(GLenum, GLenum) = nullptr;
    void(COIL_GL_APIENTRY* viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void(COIL_GL_APIENTRY* clearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
    void(COIL_GL_APIENTRY* clear)(GLbitfield) = nullptr;
    void(COIL_GL_APIENTRY* flush)() = nullptr;
    void(COIL_GL_APIENTRY* pixelStorei)(GLenum, GLint) = nullptr;
    void(COIL_GL_APIENTRY* readPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum,
                                       void*) = nullptr;

    GLuint(COIL_GL_APIENTRY* createShader)(GLenum) = nullptr;
    void(COIL_GL_APIENTRY* shaderSource)(GLuint, GLsizei, const GLchar* const*,
                                         const GLint*) = nullptr;
    void(COIL_GL_APIENTRY* compileShader)(GLuint) = nullptr;
    void(COIL_GL_APIENTRY* getShaderiv)(GLuint, GLenum, GLint*) = nullptr;
    void(COIL_GL_APIENTRY* getShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    void(COIL_GL_APIENTRY* deleteShader)(GLuint) = nullptr;
    GLuint(COIL_GL_APIENTRY* createProgram)() = nullptr;
    void(COIL_GL_APIENTRY* attachShader)(GLuint, GLuint) = nullptr;
    void(COIL_GL_APIENTRY* linkProgram)(GLuint) = nullptr;
    void(COIL_GL_APIENTRY* getProgramiv)(GLuint, GLenum, GLint*) = nullptr;
    void(COIL_GL_APIENTRY* getProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    void(COIL_GL_APIENTRY* deleteProgram)(GLuint) = nullptr;
    void(COIL_GL_APIENTRY* useProgram)(GLuint) = nullptr;
    GLint(COIL_GL_APIENTRY* getUniformLocation)(GLuint, const GLchar*) = nullptr;
    void(COIL_GL_APIENTRY* uniform1i)(GLint, GLint) = nullptr;
    void(COIL_GL_APIENTRY* uniform1f)(GLint, GLfloat) = nullptr;
    void(COIL_GL_APIENTRY* uniform2f)(GLint, GLfloat, GLfloat) = nullptr;
    void(COIL_GL_APIENTRY* uniform3f)(GLint, GLfloat, GLfloat, GLfloat) = nullptr;
    void(COIL_GL_APIENTRY* uniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*) = nullptr;

    void(COIL_GL_APIENTRY* genVertexArrays)(GLsizei, GLuint*) = nullptr;
    void(COIL_GL_APIENTRY* deleteVertexArrays)(GLsizei, const GLuint*) = nullptr;
    void(COIL_GL_APIENTRY* bindVertexArray)(GLuint) = nullptr;
    void(COIL_GL_APIENTRY* genBuffers)(GLsizei, GLuint*) = nullptr;
    void(COIL_GL_APIENTRY* deleteBuffers)(GLsizei, const GLuint*) = nullptr;
    void(COIL_GL_APIENTRY* bindBuffer)(GLenum, GLuint) = nullptr;
    void(COIL_GL_APIENTRY* bufferData)(GLenum, GLsizeiptr, const void*, GLenum) = nullptr;
    void(COIL_GL_APIENTRY* enableVertexAttribArray)(GLuint) = nullptr;
    void(COIL_GL_APIENTRY* vertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei,
                                                const void*) = nullptr;
    void(COIL_GL_APIENTRY* vertexAttribDivisor)(GLuint, GLuint) = nullptr;
    void(COIL_GL_APIENTRY* drawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei) = nullptr;

    void(COIL_GL_APIENTRY* genTextures)(GLsizei, GLuint*) = nullptr;
    void(COIL_GL_APIENTRY* deleteTextures)(GLsizei, const GLuint*) = nullptr;
    void(COIL_GL_APIENTRY* bindTexture)(GLenum, GLuint) = nullptr;
    void(COIL_GL_APIENTRY* activeTexture)(GLenum) = nullptr;
    void(COIL_GL_APIENTRY* texImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum,
                                       GLenum, const void*) = nullptr;
    void(COIL_GL_APIENTRY* texSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum,
                                          GLenum, const void*) = nullptr;
    void(COIL_GL_APIENTRY* texParameteri)(GLenum, GLenum, GLint) = nullptr;

    void(COIL_GL_APIENTRY* genFramebuffers)(GLsizei, GLuint*) = nullptr;
    void(COIL_GL_APIENTRY* deleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void(COIL_GL_APIENTRY* bindFramebuffer)(GLenum, GLuint) = nullptr;
    void(COIL_GL_APIENTRY* framebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    GLenum(COIL_GL_APIENTRY* checkFramebufferStatus)(GLenum) = nullptr;
};

/// Fills every entry of a GlFunctions through `getProcAddress`. Fails with Unavailable, naming the
/// first entry point it cannot find.
[[nodiscard]] Expected<GlFunctions> loadGlFunctions(const GetProcAddress& getProcAddress);

/// Compiles and links a program from GLSL sources in the current context. Fails with Internal,
/// carrying GL's log, if a shader does not compile or the program does not link; creates nothing
/// then.
[[nodiscard]] Expected<GLuint> linkProgram(const GlFunctions& gl, std::string_view vertexSource,
                                           std::string_view fragmentSource);

} // namespace coil::render_opengl::gl
