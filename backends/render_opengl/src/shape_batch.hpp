#pragma once

#include "glyph_atlas.hpp"

#include <coil/foundation/error.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/surface.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace coil::render_opengl::detail {

/// An axis-aligned box in pixel space, [x0, x1) x [y0, y1), y down from the target's top.
struct PixelBox {
    float x0 = 0.0F;
    float y0 = 0.0F;
    float x1 = 0.0F;
    float y1 = 0.0F;

    /// Also true when a coordinate is NaN.
    [[nodiscard]] bool isEmpty() const noexcept { return !(x1 > x0) || !(y1 > y0); }

    friend constexpr bool operator==(PixelBox, PixelBox) = default;
};

/// How the shader computes a shape's coverage; the same formulas as render_software (ADR-0020
/// decision 7).
enum class ShapeKind : std::uint8_t {
    Rect = 0, ///< Pixel area inside `box`.
    /// One-pixel ramp across the rounded outline of `box`, or one longer by `inner.x` pixels.
    RoundedRect = 1,
    Border = 2, ///< Rounded `box` minus rounded `inner`.
    /// Atlas coverage: `box` is the bitmap's pixels, `inner.xy` its texel; `inner.z` is 1 for a
    /// glyph with colours of its own.
    Glyph = 3,
    /// A GPU surface over `box` (area coverage): `inner.zw` is its size in texels, `params.y` its
    /// GL texture.
    Surface = 4,
    /// Mesh triangles drawn by the mesh shader: `params.y` is the first corner in
    /// ShapeFrame::corners, `params.z` the number of corners (SPEC-0054).
    Mesh = 5,
};

/// One instance of the shape shader: a quad of whole pixels and what to cover within it. Laid out
/// as eight vec4 attributes.
struct ShapeInstance {
    std::array<float, 4> quad{};  ///< Whole pixels drawn: x0, y0, x1, y1.
    std::array<float, 4> box{};   ///< The shape's box, x0, y0, x1, y1.
    std::array<float, 4> radii{}; ///< Top-left, top-right, bottom-right, bottom-left.
    /// Border: the inner box (all 0 when empty). RoundedRect: x is its softness. Surface: the part
    /// shown, in its pixels.
    std::array<float, 4> inner{};
    /// Border: the inner box's radii. Surface: its height, and 1 to show it smoothly.
    std::array<float, 4> innerRadii{};
    std::array<float, 4> color{}; ///< Premultiplied RGBA, components in [0, 1].
    std::array<float, 4> clip{};  ///< The clip box in force.
    /// x: ShapeKind; z: 0 for the solid `color`, else 1 + the paint's row in ShapeFrame::paints
    /// (Rect, RoundedRect and Border).
    std::array<float, 4> params{};

    friend bool operator==(const ShapeInstance&, const ShapeInstance&) = default;
};

static_assert(sizeof(ShapeInstance) == std::size_t{8} * 4 * sizeof(float),
              "eight tightly packed vec4");

/// One corner of a mesh triangle, in pixels, laid out as three vec4 attributes (SPEC-0054).
struct MeshCorner {
    std::array<float, 4>
        point{}; ///< x, y (snapped to 1/256 pixel), coverage, paint row (0: solid).
    std::array<float, 4> color{}; ///< Premultiplied solid colour.
    std::array<float, 4> clip{};  ///< The clip box in force.

    friend bool operator==(const MeshCorner&, const MeshCorner&) = default;
};

static_assert(sizeof(MeshCorner) == std::size_t{3} * 4 * sizeof(float), "three packed vec4");

/// Texels per gradient row: a two-texel header, then two texels per stop.
[[nodiscard]] constexpr std::size_t paintTexels(std::size_t stops) noexcept {
    return 2 + (2 * stops);
}

/// What a frame draws: instances in order, the corners of its meshes, and its gradients as rows of
/// RGBA float texels, `paintWidth` texels each (the shaders' layout, shaders.hpp).
struct ShapeFrame {
    std::vector<ShapeInstance> instances;
    std::vector<MeshCorner> corners;
    std::vector<std::array<float, 4>> paints;
    std::uint32_t paintWidth = 0;
    std::uint32_t paintRows = 0;
};

/// Where glyph runs get their bitmaps; both null for a renderer without text.
struct GlyphSource {
    const render::FontRasterizer* rasterizer = nullptr;
    GlyphAtlas* atlas = nullptr;
};

/// A GPU surface as the shader samples it.
struct SurfaceTexture {
    std::uint32_t texture = 0;
    render::SurfaceSize size;
};

/// The renderer's surfaces, by SurfaceId value.
using SurfaceTextures = std::unordered_map<std::uint64_t, SurfaceTexture>;

/// Everything `frame` draws (buildShapes' rules, plus SPEC-0054): a FillMesh becomes one Mesh
/// instance and three corners per triangle, culled when it lies outside the target or its clip;
/// gradient paints get a row each; a gradient without stops draws nothing.
[[nodiscard]] Expected<std::optional<ShapeFrame>>
buildFrame(const render::DrawList& frame, float scale, std::uint32_t width, std::uint32_t height,
           GlyphSource glyphs = {}, const SurfaceTextures& surfaces = {});

/// The instances for `frame`, in drawing order, on a target of `width` x `height` pixels at
/// `scale` pixels per DIP. Like render_software: shapes with a non-finite or empty box draw
/// nothing; clips nest and an unmatched PopClip is ignored; anything outside
/// the target or its clip gets no instance. Glyphs are placed as SPEC-0033 rules 3-5 say: at pixel
/// size run.size x scale, pen rounded to whole pixels. nullopt when the atlas is full (clear it and
/// build again). DrawSurface becomes one Surface instance (none for an empty surface). Fails with
/// the rasterizer's error, Unavailable for glyphs without a source, or NotFound for a surface not
/// in `surfaces`.
[[nodiscard]] Expected<std::optional<std::vector<ShapeInstance>>>
buildShapes(const render::DrawList& frame, float scale, std::uint32_t width, std::uint32_t height,
            GlyphSource glyphs = {}, const SurfaceTextures& surfaces = {});

} // namespace coil::render_opengl::detail
