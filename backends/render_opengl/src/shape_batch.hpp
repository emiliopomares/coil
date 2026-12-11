#pragma once

#include <coil/render/draw_list.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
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
    Rect = 0,        ///< Pixel area inside `box`.
    RoundedRect = 1, ///< One-pixel ramp across the rounded outline of `box`.
    Border = 2,      ///< Rounded `box` minus rounded `inner`.
};

/// One instance of the shape shader: a quad of whole pixels and what to cover within it. Laid out
/// as eight vec4 attributes.
struct ShapeInstance {
    std::array<float, 4> quad{};       ///< Whole pixels drawn: x0, y0, x1, y1.
    std::array<float, 4> box{};        ///< The shape's box, x0, y0, x1, y1.
    std::array<float, 4> radii{};      ///< Top-left, top-right, bottom-right, bottom-left.
    std::array<float, 4> inner{};      ///< Border only: the inner box (all 0 when empty).
    std::array<float, 4> innerRadii{}; ///< Border only: the inner box's radii.
    std::array<float, 4> color{};      ///< Premultiplied RGBA, components in [0, 1].
    std::array<float, 4> clip{};       ///< The clip box in force.
    std::array<float, 4> params{};     ///< x: ShapeKind.

    friend bool operator==(const ShapeInstance&, const ShapeInstance&) = default;
};

static_assert(sizeof(ShapeInstance) == std::size_t{8} * 4 * sizeof(float),
              "eight tightly packed vec4");

/// The instances for the shapes of `frame`, in drawing order, on a target of `width` x `height`
/// pixels at `scale` pixels per DIP. Like render_software: shapes with a non-finite or empty box,
/// and gradient paints, draw nothing; clips nest and an unmatched PopClip is ignored; a shape
/// outside the target or its clip gets no instance. Glyph runs are skipped.
[[nodiscard]] std::vector<ShapeInstance> buildShapes(const render::DrawList& frame, float scale,
                                                     std::uint32_t width, std::uint32_t height);

} // namespace coil::render_opengl::detail
