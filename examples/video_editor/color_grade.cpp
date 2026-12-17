#include "color_grade.hpp"

#include <coil/foundation/image.hpp>
#include <coil/widgets/curve.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace video_editor {

namespace {

float clampTo(float value, float low, float high) {
    return std::isnan(value) ? 0.0F : std::clamp(value, low, high);
}

std::uint8_t toByte(float value) {
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

float toUnit(std::uint8_t value) {
    return static_cast<float>(value) / 255.0F;
}

/// One channel of an HSL colour, for the hue `h` in turns shifted by a third either way.
float hueChannel(float p, float q, float h) {
    if (h < 0.0F) {
        h += 1.0F;
    }
    if (h > 1.0F) {
        h -= 1.0F;
    }
    if (h < 1.0F / 6.0F) {
        return p + ((q - p) * 6.0F * h);
    }
    if (h < 0.5F) {
        return q;
    }
    if (h < 2.0F / 3.0F) {
        return p + ((q - p) * ((2.0F / 3.0F) - h) * 6.0F);
    }
    return p;
}

} // namespace

Grade clamped(Grade grade) noexcept {
    return Grade{.hue = clampTo(grade.hue, -180.0F, 180.0F),
                 .saturation = clampTo(grade.saturation, -1.0F, 1.0F),
                 .lightness = clampTo(grade.lightness, -1.0F, 1.0F)};
}

Hsl toHsl(Rgb color) noexcept {
    const float high = std::max({color.r, color.g, color.b});
    const float low = std::min({color.r, color.g, color.b});
    const float lightness = (high + low) / 2.0F;
    const float range = high - low;
    if (range <= 0.0F) {
        return Hsl{.hue = 0.0F, .saturation = 0.0F, .lightness = lightness};
    }
    const float saturation = lightness > 0.5F ? range / (2.0F - high - low) : range / (high + low);
    float hue = 0.0F;
    if (high == color.r) {
        hue = ((color.g - color.b) / range) + (color.g < color.b ? 6.0F : 0.0F);
    } else if (high == color.g) {
        hue = ((color.b - color.r) / range) + 2.0F;
    } else {
        hue = ((color.r - color.g) / range) + 4.0F;
    }
    return Hsl{.hue = hue * 60.0F, .saturation = saturation, .lightness = lightness};
}

Rgb toRgb(Hsl color) noexcept {
    const float s = std::clamp(color.saturation, 0.0F, 1.0F);
    const float l = std::clamp(color.lightness, 0.0F, 1.0F);
    if (s <= 0.0F) {
        return Rgb{.r = l, .g = l, .b = l};
    }
    const float q = l < 0.5F ? l * (1.0F + s) : l + s - (l * s);
    const float p = (2.0F * l) - q;
    float h = std::fmod(color.hue, 360.0F) / 360.0F;
    if (h < 0.0F) {
        h += 1.0F;
    }
    return Rgb{.r = hueChannel(p, q, h + (1.0F / 3.0F)),
               .g = hueChannel(p, q, h),
               .b = hueChannel(p, q, h - (1.0F / 3.0F))};
}

Rgb graded(Rgb color, Grade grade) noexcept {
    const Grade g = clamped(grade);
    Hsl hsl = toHsl(color);
    hsl.hue += g.hue;
    hsl.saturation = std::clamp(hsl.saturation * (1.0F + g.saturation), 0.0F, 1.0F);
    hsl.lightness = g.lightness >= 0.0F ? hsl.lightness + ((1.0F - hsl.lightness) * g.lightness)
                                        : hsl.lightness * (1.0F + g.lightness);
    return toRgb(hsl);
}

coil::widgets::Curve neutralTone() {
    return coil::widgets::Curve{{{.x = 0.0, .y = 0.0}, {.x = 1.0, .y = 1.0}}};
}

coil::Image applyGrade(const coil::Image& image, Grade grade, const coil::widgets::Curve& tone) {
    coil::Image out = image;
    if (clamped(grade) != Grade{}) {
        for (coil::Pixel& pixel : out.pixels()) {
            const Rgb color = graded(
                Rgb{.r = toUnit(pixel.r), .g = toUnit(pixel.g), .b = toUnit(pixel.b)}, grade);
            pixel.r = toByte(color.r);
            pixel.g = toByte(color.g);
            pixel.b = toByte(color.b);
        }
    }
    if (tone != neutralTone()) {
        std::array<std::uint8_t, 256> levels{};
        for (std::size_t level = 0; level < levels.size(); ++level) {
            levels.at(level) =
                toByte(static_cast<float>(tone.at(static_cast<double>(level) / 255.0)));
        }
        for (coil::Pixel& pixel : out.pixels()) {
            pixel.r = levels.at(pixel.r);
            pixel.g = levels.at(pixel.g);
            pixel.b = levels.at(pixel.b);
        }
    }
    return out;
}

std::uint8_t lumaOf(coil::Pixel pixel) noexcept {
    return toByte((0.2126F * toUnit(pixel.r)) + (0.7152F * toUnit(pixel.g)) +
                  (0.0722F * toUnit(pixel.b)));
}

Histogram histogramOf(const coil::Image& image) {
    Histogram histogram;
    for (const coil::Pixel pixel : image.pixels()) {
        if (pixel.a == 0) {
            continue;
        }
        ++histogram.red.at(pixel.r);
        ++histogram.green.at(pixel.g);
        ++histogram.blue.at(pixel.b);
        ++histogram.luma.at(lumaOf(pixel));
        ++histogram.pixels;
    }
    return histogram;
}

} // namespace video_editor
