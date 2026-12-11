#include "gl_api.hpp"

#include <coil/foundation/error.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>

#include <bit>
#include <format>
#include <string_view>

namespace coil::render_opengl::detail {

namespace {

/// Fills the entries of a table one by one, remembering the first that is missing.
class Loader {
public:
    explicit Loader(const GetProcAddress& getProcAddress)
        : m_get{&getProcAddress} {}

    template <typename Function>
    void operator()(Function& entry, const char* name) {
        const GlProc proc = (*m_get)(name);
        if (proc == nullptr) {
            if (m_missing.empty()) {
                m_missing = name;
            }
            return;
        }
        // Loading GL means giving each entry point its real type: GL hands out every function as
        // void(*)(), and the specification guarantees the address is that function's. Approved
        // exception (2026-12-11), the only one in render_opengl.
        entry = std::bit_cast<Function>(proc); // NOLINT(bugprone-bitwise-pointer-cast)
    }

    [[nodiscard]] std::string_view missing() const noexcept { return m_missing; }

private:
    const GetProcAddress* m_get;
    std::string_view m_missing;
};

} // namespace

Expected<GlFunctions> loadGlFunctions(const GetProcAddress& getProcAddress) {
    GlFunctions gl;
    Loader load{getProcAddress};
    load(gl.getError, "glGetError");
    load(gl.getIntegerv, "glGetIntegerv");
    load(gl.enable, "glEnable");
    load(gl.disable, "glDisable");
    load(gl.isEnabled, "glIsEnabled");
    load(gl.blendFuncSeparate, "glBlendFuncSeparate");
    load(gl.blendEquationSeparate, "glBlendEquationSeparate");
    load(gl.viewport, "glViewport");
    load(gl.clearColor, "glClearColor");
    load(gl.clear, "glClear");
    load(gl.flush, "glFlush");
    load(gl.pixelStorei, "glPixelStorei");
    load(gl.readPixels, "glReadPixels");
    load(gl.createShader, "glCreateShader");
    load(gl.shaderSource, "glShaderSource");
    load(gl.compileShader, "glCompileShader");
    load(gl.getShaderiv, "glGetShaderiv");
    load(gl.getShaderInfoLog, "glGetShaderInfoLog");
    load(gl.deleteShader, "glDeleteShader");
    load(gl.createProgram, "glCreateProgram");
    load(gl.attachShader, "glAttachShader");
    load(gl.linkProgram, "glLinkProgram");
    load(gl.getProgramiv, "glGetProgramiv");
    load(gl.getProgramInfoLog, "glGetProgramInfoLog");
    load(gl.deleteProgram, "glDeleteProgram");
    load(gl.useProgram, "glUseProgram");
    load(gl.getUniformLocation, "glGetUniformLocation");
    load(gl.uniform1i, "glUniform1i");
    load(gl.uniform2f, "glUniform2f");
    load(gl.genVertexArrays, "glGenVertexArrays");
    load(gl.deleteVertexArrays, "glDeleteVertexArrays");
    load(gl.bindVertexArray, "glBindVertexArray");
    load(gl.genBuffers, "glGenBuffers");
    load(gl.deleteBuffers, "glDeleteBuffers");
    load(gl.bindBuffer, "glBindBuffer");
    load(gl.bufferData, "glBufferData");
    load(gl.enableVertexAttribArray, "glEnableVertexAttribArray");
    load(gl.vertexAttribPointer, "glVertexAttribPointer");
    load(gl.vertexAttribDivisor, "glVertexAttribDivisor");
    load(gl.drawArraysInstanced, "glDrawArraysInstanced");
    load(gl.genTextures, "glGenTextures");
    load(gl.deleteTextures, "glDeleteTextures");
    load(gl.bindTexture, "glBindTexture");
    load(gl.activeTexture, "glActiveTexture");
    load(gl.texImage2D, "glTexImage2D");
    load(gl.texSubImage2D, "glTexSubImage2D");
    load(gl.texParameteri, "glTexParameteri");
    load(gl.genFramebuffers, "glGenFramebuffers");
    load(gl.deleteFramebuffers, "glDeleteFramebuffers");
    load(gl.bindFramebuffer, "glBindFramebuffer");
    load(gl.framebufferTexture2D, "glFramebufferTexture2D");
    load(gl.checkFramebufferStatus, "glCheckFramebufferStatus");
    if (!load.missing().empty()) {
        return makeUnexpected(ErrorCode::Unavailable,
                              std::format("GL entry point {} is missing", load.missing()));
    }
    return gl;
}

} // namespace coil::render_opengl::detail
