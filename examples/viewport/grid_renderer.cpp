#include "grid_renderer.hpp"

#include "orbit_camera.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render_opengl/gl_api.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>

#include <algorithm>
#include <expected>
#include <memory>
#include <string_view>

namespace viewport_demo {

namespace {

namespace gl = coil::render_opengl::gl;
using coil::foundation::Expected;

/// One triangle covering the whole view, made from gl_VertexID (no vertex buffer).
constexpr std::string_view kVertexShader = R"(#version 410 core
out vec2 vNdc;
void main() {
    vNdc = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);
    gl_Position = vec4(vNdc, 0.0, 1.0);
}
)";

/// Per pixel: the view ray through it, its hit on the ground (y = 0) if any, and there the grid
/// lines anti-aliased over one pixel (fwidth), thinned out where they would crowd, and faded into
/// the sky with distance.
constexpr std::string_view kFragmentShader = R"(#version 410 core
in vec2 vNdc;
out vec4 fragColor;
uniform mat4 inverseViewProjection;
uniform vec3 eye;
uniform float fadeDistance;

vec3 unproject(float depth) {
    vec4 point = inverseViewProjection * vec4(vNdc, depth, 1.0);
    return point.xyz / point.w;
}

// 1 on a line of a grid with unit spacing in `coord`, 0 a pixel or more away from one, and
// nothing where the lines would be closer than a few pixels.
float lines(vec2 coord) {
    vec2 width = max(fwidth(coord), vec2(1e-6));
    vec2 distance = abs(fract(coord - 0.5) - 0.5) / width;
    float crowding = 1.0 - smoothstep(0.15, 0.5, max(width.x, width.y));
    return (1.0 - min(min(distance.x, distance.y), 1.0)) * crowding;
}

// 1 on the line coord = 0, fading out over 1.5 pixels.
float axis(float coord) {
    return 1.0 - min(abs(coord) / max(1.5 * fwidth(coord), 1e-6), 1.0);
}

void main() {
    vec3 nearPoint = unproject(-1.0);
    vec3 farPoint = unproject(1.0);
    vec3 ray = farPoint - nearPoint;
    float up = normalize(ray).y;
    vec3 sky = mix(vec3(0.20, 0.21, 0.24), vec3(0.11, 0.12, 0.15), clamp(up * 2.0, 0.0, 1.0));
    float along = ray.y != 0.0 ? -nearPoint.y / ray.y : -1.0;
    // Derivatives (fwidth) are only defined outside non-uniform branches, so the ground is
    // computed for every pixel and only blended in where the ray hits it.
    vec3 hit = nearPoint + clamp(along, 0.0, 1.0) * ray;
    vec3 ground = vec3(0.17, 0.17, 0.19);
    ground = mix(ground, vec3(0.30, 0.30, 0.33), lines(hit.xz));
    ground = mix(ground, vec3(0.46, 0.46, 0.50), lines(hit.xz / 10.0));
    ground = mix(ground, vec3(0.86, 0.28, 0.28), axis(hit.z));
    ground = mix(ground, vec3(0.28, 0.48, 0.92), axis(hit.x));
    float onGround = along > 0.0 && along <= 1.0 ? 1.0 : 0.0;
    float fade = 1.0 - smoothstep(0.25 * fadeDistance, fadeDistance, length(hit - eye));
    fragColor = vec4(mix(sky, ground, fade * onGround), 1.0);
}
)";

/// How far the grid reaches, for a camera `distance` from its target.
[[nodiscard]] float fadeDistanceFor(float distance) noexcept {
    return std::max(60.0F, distance * 25.0F);
}

} // namespace

Expected<std::unique_ptr<GridRenderer>>
GridRenderer::create(const coil::render_opengl::GetProcAddress& getProcAddress) {
    Expected<gl::GlFunctions> functions = gl::loadGlFunctions(getProcAddress);
    if (!functions) {
        return std::unexpected{functions.error()};
    }
    const Expected<gl::GLuint> program =
        gl::linkProgram(*functions, kVertexShader, kFragmentShader);
    if (!program) {
        return std::unexpected{program.error()};
    }
    gl::GLuint vertexArray = 0;
    functions->genVertexArrays(1, &vertexArray);
    return std::make_unique<GridRenderer>(ConstructionKey{}, *functions, *program, vertexArray);
}

GridRenderer::GridRenderer(ConstructionKey /*key*/, gl::GlFunctions gl, gl::GLuint program,
                           gl::GLuint vertexArray)
    : m_gl{gl}
    , m_program{program}
    , m_vertexArray{vertexArray}
    , m_inverseViewProjection{m_gl.getUniformLocation(program, "inverseViewProjection")}
    , m_eye{m_gl.getUniformLocation(program, "eye")}
    , m_fadeDistance{m_gl.getUniformLocation(program, "fadeDistance")} {}

GridRenderer::~GridRenderer() {
    m_gl.deleteVertexArrays(1, &m_vertexArray);
    m_gl.deleteProgram(m_program);
}

Expected<void> GridRenderer::draw(const coil::render_opengl::GlSurface& target,
                                  const OrbitCamera& camera, coil::foundation::Size size) const {
    if (target.width == 0 || target.height == 0) {
        return {};
    }
    m_gl.bindFramebuffer(gl::kGlFramebuffer, target.framebuffer);
    m_gl.viewport(0, 0, static_cast<gl::GLsizei>(target.width),
                  static_cast<gl::GLsizei>(target.height));
    m_gl.disable(gl::kGlBlend);
    m_gl.disable(gl::kGlScissorTest);
    m_gl.disable(gl::kGlDepthTest);
    m_gl.disable(gl::kGlStencilTest);
    m_gl.disable(gl::kGlCullFace);
    m_gl.useProgram(m_program);
    const Mat4 inverse = camera.inverseViewProjection(size);
    m_gl.uniformMatrix4fv(m_inverseViewProjection, 1, 0, inverse.data());
    const Vec3 eye = camera.eye();
    m_gl.uniform3f(m_eye, eye.x, eye.y, eye.z);
    m_gl.uniform1f(m_fadeDistance, fadeDistanceFor(camera.distance()));
    m_gl.bindVertexArray(m_vertexArray);
    m_gl.drawArraysInstanced(gl::kGlTriangles, 0, 3, 1);
    m_gl.bindVertexArray(0);
    m_gl.useProgram(0);
    m_gl.bindFramebuffer(gl::kGlFramebuffer, 0);
    if (const gl::GLenum error = m_gl.getError(); error != gl::kGlNoError) {
        return coil::foundation::makeUnexpected(coil::foundation::ErrorCode::Internal,
                                                "drawing the grid raised a GL error");
    }
    return {};
}

} // namespace viewport_demo
