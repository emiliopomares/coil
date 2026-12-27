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

namespace coil::render_vulkan::detail {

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

/// How the shader computes a shape's coverage; the same formulas as render_software and
/// render_opengl.
enum class ShapeKind : std::uint8_t {
    Rect = 0,        ///< Pixel area inside `box`.
    RoundedRect = 1, ///< One-pixel ramp across rounded outline, or blurred by `inner.x`.
    Border = 2,      ///< Rounded `box` minus rounded `inner`.
    Glyph = 3,       ///< Atlas coverage (`inner.xy` texel, `inner.z == 1` for coloured glyph).
    Surface = 4,     ///< GPU surface over `box`: `params.y` is its surface slot index.
    Mesh = 5,        ///< Mesh triangles: `params.y` first corner, `params.z` corner count.
};

/// One instance of the shape shader: a quad of whole pixels and what to cover within it.
struct ShapeInstance {
    std::array<float, 4> quad{};
    std::array<float, 4> box{};
    std::array<float, 4> radii{};
    std::array<float, 4> inner{};
    std::array<float, 4> innerRadii{};
    std::array<float, 4> color{};
    std::array<float, 4> clip{};
    std::array<float, 4> params{};

    friend bool operator==(const ShapeInstance&, const ShapeInstance&) = default;
};

static_assert(sizeof(ShapeInstance) == std::size_t{8} * 4 * sizeof(float),
              "eight tightly packed float4");

/// One corner of a mesh triangle, in pixels, laid out as three float4s.
struct MeshCorner {
    std::array<float, 4> point{};
    std::array<float, 4> color{};
    std::array<float, 4> clip{};

    friend bool operator==(const MeshCorner&, const MeshCorner&) = default;
};

static_assert(sizeof(MeshCorner) == std::size_t{3} * 4 * sizeof(float), "three packed float4");

/// Texels per gradient row: a two-texel header, then two texels per stop.
[[nodiscard]] constexpr std::size_t paintTexels(std::size_t stops) noexcept {
    return 2 + (2 * stops);
}

/// What a frame draws: instances in order, mesh corners, and gradient rows as RGBA32F texels.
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

/// A GPU surface as the shape builder sees it: `slot` indexes the frame's Vulkan texture table.
struct SurfaceTexture {
    std::uint32_t slot = 0;
    render::SurfaceSize size;
};

/// The renderer's surfaces, by SurfaceId value.
using SurfaceTextures = std::unordered_map<std::uint64_t, SurfaceTexture>;

[[nodiscard]] Expected<std::optional<ShapeFrame>>
buildFrame(const render::DrawList& frame, float scale, std::uint32_t width, std::uint32_t height,
           GlyphSource glyphs = {}, const SurfaceTextures& surfaces = {});

} // namespace coil::render_vulkan::detail
