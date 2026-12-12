#pragma once

#include "orbit_camera.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render_opengl/gl_api.hpp>
#include <coil/render_opengl/opengl_render_backend.hpp>

#include <memory>

namespace viewport_demo {

/// Draws an endless ground grid (1-unit minor lines, 10-unit major lines, the X axis red and the Z
/// axis blue, fading with distance) over a sky gradient, with one full-screen triangle whose
/// fragment shader intersects each pixel's view ray with the plane y = 0. Uses the GL context
/// current when it is created; every call needs that context current.
class GridRenderer {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Compiles the grid's program in the current context, loading GL through `getProcAddress`.
    [[nodiscard]] static coil::foundation::Expected<std::unique_ptr<GridRenderer>>
    create(const coil::render_opengl::GetProcAddress& getProcAddress);

    GridRenderer(ConstructionKey key, coil::render_opengl::gl::GlFunctions gl,
                 coil::render_opengl::gl::GLuint program,
                 coil::render_opengl::gl::GLuint vertexArray);
    ~GridRenderer();
    GridRenderer(const GridRenderer&) = delete;
    GridRenderer& operator=(const GridRenderer&) = delete;
    GridRenderer(GridRenderer&&) = delete;
    GridRenderer& operator=(GridRenderer&&) = delete;

    /// Draws the scene seen by `camera` into all of `target`, a view `size` DIPs big. Leaves
    /// framebuffer, program and vertex array bindings at 0. Nothing for an empty target.
    [[nodiscard]] coil::foundation::Expected<void>
    draw(const coil::render_opengl::GlSurface& target, const OrbitCamera& camera,
         coil::foundation::Size size) const;

private:
    coil::render_opengl::gl::GlFunctions m_gl;
    coil::render_opengl::gl::GLuint m_program;
    coil::render_opengl::gl::GLuint m_vertexArray;
    coil::render_opengl::gl::GLint m_inverseViewProjection;
    coil::render_opengl::gl::GLint m_eye;
    coil::render_opengl::gl::GLint m_fadeDistance;
};

} // namespace viewport_demo
