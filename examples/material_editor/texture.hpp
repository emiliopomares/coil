#pragma once

#include <coil/foundation/image.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace material_editor {

/// Three values of a texture: a colour (stored as it is shown, sRGB-encoded, 0 to 1) or, in a UV
/// texture, u in `r` and v in `g`.
struct Texel {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;

    friend constexpr bool operator==(Texel, Texel) = default;
};

[[nodiscard]] constexpr Texel operator+(Texel a, Texel b) noexcept {
    return {.r = a.r + b.r, .g = a.g + b.g, .b = a.b + b.b};
}

[[nodiscard]] constexpr Texel operator*(Texel a, Texel b) noexcept {
    return {.r = a.r * b.r, .g = a.g * b.g, .b = a.b * b.b};
}

[[nodiscard]] constexpr Texel operator*(Texel a, float k) noexcept {
    return {.r = a.r * k, .g = a.g * k, .b = a.b * k};
}

/// `a` at t = 0, `b` at t = 1.
[[nodiscard]] constexpr Texel mix(Texel a, Texel b, float t) noexcept {
    return (a * (1.0F - t)) + (b * t);
}

/// Each value limited to [0, 1].
[[nodiscard]] Texel saturate(Texel value) noexcept;

/// How bright a colour looks, 0 to 1 (Rec. 709 weights).
[[nodiscard]] float luminance(Texel value) noexcept;

/// A width x height grid of texels, top row first.
class Texture {
public:
    Texture() = default;
    /// Every texel is `fill`.
    Texture(std::uint32_t width, std::uint32_t height, Texel fill = {});

    [[nodiscard]] std::uint32_t width() const noexcept { return m_width; }

    [[nodiscard]] std::uint32_t height() const noexcept { return m_height; }

    [[nodiscard]] bool empty() const noexcept { return m_texels.empty(); }

    /// Precondition: (x, y) is inside the texture.
    [[nodiscard]] Texel at(std::uint32_t x, std::uint32_t y) const;

    [[nodiscard]] const std::vector<Texel>& texels() const noexcept { return m_texels; }

    [[nodiscard]] std::vector<Texel>& texels() noexcept { return m_texels; }

    /// The colour at (u, v), where the texture covers [0, 1] x [0, 1] from its top-left corner and
    /// repeats beyond; bilinear between texel centres. Black if empty.
    [[nodiscard]] Texel sample(float u, float v) const;

    friend bool operator==(const Texture&, const Texture&) = default;

private:
    std::uint32_t m_width = 0;
    std::uint32_t m_height = 0;
    std::vector<Texel> m_texels;
};

/// A picture ready to be sampled at any size: the picture over black, then halved (each texel the
/// mean of the ones it covers) down to 1 x 1, so that shrinking it does not shimmer.
class Pyramid {
public:
    Pyramid() = default;
    explicit Pyramid(const coil::Image& image);

    [[nodiscard]] bool empty() const noexcept { return m_levels.empty(); }

    [[nodiscard]] std::size_t levels() const noexcept { return m_levels.size(); }

    /// Level 0 is the full picture. Precondition: level < levels().
    [[nodiscard]] const Texture& level(std::size_t level) const { return m_levels.at(level); }

    /// The colour at (u, v) when one output pixel covers `du` x `dv` of the picture. Black if
    /// empty.
    [[nodiscard]] Texel sample(float u, float v, float du, float dv) const;

private:
    std::vector<Texture> m_levels;
};

/// `texture` as an opaque image, values limited to [0, 1].
[[nodiscard]] coil::Image toImage(const Texture& texture);

} // namespace material_editor
