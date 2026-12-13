#pragma once

#include <coil/foundation/geometry.hpp>

#include <cstdint>
#include <vector>

namespace coil::render {

/// One corner of a mesh's triangles (SPEC-0054 rule 4). A backend at `scale` pixels per DIP places
/// it at `position * scale + coreOffset * core + fringeOffset`, where `core` is the stroke's core
/// half-width in pixels (vertexPixel), so that anti-aliasing stays one pixel wide at any scale.
struct MeshVertex {
    Point position;     ///< DIPs.
    Point coreOffset;   ///< Multiplied by the core half-width, in pixels.
    Point fringeOffset; ///< Pixels.
    float coverage = 1.0F;

    friend constexpr bool operator==(MeshVertex, MeshVertex) = default;
};

/// Triangles to fill with a paint: the result of tessellating a path (tessellate.hpp), or built by
/// hand. Plain data: copyable, movable, comparable.
struct Mesh {
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices; ///< Three per triangle, into `vertices`.
    float halfWidth = 0.0F;             ///< A stroke's half width in DIPs; 0 for fills.

    friend bool operator==(const Mesh&, const Mesh&) = default;
};

/// Where `vertex` of `mesh` lands on a target of `scale` pixels per DIP, in pixels (rule 4): the
/// core half-width is max(halfWidth * scale - 0.5, 0) for a stroke and 0 for a fill.
[[nodiscard]] Point vertexPixel(const Mesh& mesh, const MeshVertex& vertex, float scale) noexcept;

/// `vertex`'s coverage at `scale` (rule 4): strokes thinner than a pixel fade by their width.
[[nodiscard]] float vertexCoverage(const Mesh& mesh, const MeshVertex& vertex,
                                   float scale) noexcept;

} // namespace coil::render
