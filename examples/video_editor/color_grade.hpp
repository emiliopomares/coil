#pragma once

#include <coil/foundation/image.hpp>
#include <coil/widgets/curve.hpp>

#include <array>
#include <cstdint>

namespace video_editor {

/// A colour grade: shifts applied to every pixel in HSL (hue, saturation, lightness).
struct Grade {
    float hue = 0.0F;        ///< Degrees in [-180, 180]: the hue is rotated by this much.
    float saturation = 0.0F; ///< In [-1, 1]: -1 greys everything out, 1 doubles the saturation.
    float lightness = 0.0F;  ///< In [-1, 1]: -1 is black, 1 is white, 0 changes nothing.

    friend constexpr bool operator==(Grade, Grade) = default;
};

/// `grade` with every value clamped into its range (NaN becomes 0).
[[nodiscard]] Grade clamped(Grade grade) noexcept;

/// A colour's hue (degrees in [0, 360)), saturation and lightness (both in [0, 1]).
struct Hsl {
    float hue = 0.0F;
    float saturation = 0.0F;
    float lightness = 0.0F;
};

/// Red, green and blue in [0, 1].
struct Rgb {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
};

[[nodiscard]] Hsl toHsl(Rgb color) noexcept;
[[nodiscard]] Rgb toRgb(Hsl color) noexcept;

/// `color` graded: hue rotated by grade.hue; saturation scaled by 1 + grade.saturation (then
/// clamped); lightness moved towards white by grade.lightness of the way when positive, or towards
/// black when negative.
[[nodiscard]] Rgb graded(Rgb color, Grade grade) noexcept;

/// The tone curve that changes nothing: what comes in, 0 to 1, goes out.
[[nodiscard]] coil::widgets::Curve neutralTone();

/// `image` with every pixel graded, and then each of its channels put through `tone` (0 to 1 in and
/// out); alpha is kept. A neutral grade and tone return an exact copy.
[[nodiscard]] coil::Image applyGrade(const coil::Image& image, Grade grade,
                                     const coil::widgets::Curve& tone);

/// How many pixels have each 8-bit value, per channel; `luma` uses Rec. 709 weights.
struct Histogram {
    std::array<std::uint32_t, 256> red{};
    std::array<std::uint32_t, 256> green{};
    std::array<std::uint32_t, 256> blue{};
    std::array<std::uint32_t, 256> luma{};
    std::uint32_t pixels = 0;

    friend bool operator==(const Histogram&, const Histogram&) = default;
};

/// The histogram of `image`'s pixels; fully transparent pixels are not counted.
[[nodiscard]] Histogram histogramOf(const coil::Image& image);

/// A pixel's Rec. 709 luma, rounded to 8 bits.
[[nodiscard]] std::uint8_t lumaOf(coil::Pixel pixel) noexcept;

} // namespace video_editor
