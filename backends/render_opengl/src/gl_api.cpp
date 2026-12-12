#include <coil/foundation/error.hpp>
#include <coil/render_opengl/gl_api.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

namespace coil::render_opengl::gl {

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
    gl.getShaderiv(shader, kGlCompileStatus, &compiled);
    if (compiled == 0) {
        GLint logLength = 0;
        gl.getShaderiv(shader, kGlInfoLogLength, &logLength);
        std::string log(static_cast<std::size_t>(std::max(logLength, 1)), '\0');
        gl.getShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
        gl.deleteShader(shader);
        return makeUnexpected(ErrorCode::Internal,
                              std::format("shader does not compile: {}", withoutNul(log)));
    }
    return shader;
}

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
    load(gl.uniform1f, "glUniform1f");
    load(gl.uniform2f, "glUniform2f");
    load(gl.uniform3f, "glUniform3f");
    load(gl.uniformMatrix4fv, "glUniformMatrix4fv");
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

Expected<GLuint> linkProgram(const GlFunctions& gl, std::string_view vertexSource,
                             std::string_view fragmentSource) {
    const Expected<GLuint> vertex = compileShader(gl, kGlVertexShader, vertexSource);
    if (!vertex) {
        return vertex;
    }
    const Expected<GLuint> fragment = compileShader(gl, kGlFragmentShader, fragmentSource);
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
    gl.getProgramiv(program, kGlLinkStatus, &linked);
    if (linked == 0) {
        GLint logLength = 0;
        gl.getProgramiv(program, kGlInfoLogLength, &logLength);
        std::string log(static_cast<std::size_t>(std::max(logLength, 1)), '\0');
        gl.getProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        gl.deleteProgram(program);
        return makeUnexpected(ErrorCode::Internal,
                              std::format("shader program does not link: {}", withoutNul(log)));
    }
    return program;
}

} // namespace coil::render_opengl::gl
