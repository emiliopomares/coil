#include "image_resize.hpp"

#include <coil/foundation/image.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace material_editor {

namespace {

/// A pixel with its colour multiplied by its alpha.
struct Premultiplied {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float a = 0.0F;

    void add(const Premultiplied& other, float weight) noexcept {
        r += other.r * weight;
        g += other.g * weight;
        b += other.b * weight;
        a += other.a * weight;
    }
};

/// The source pixels one output pixel mixes, from `first` on.
struct Mix {
    std::size_t first = 0;
    std::vector<float> weights; ///< They sum to 1.
};

/// A triangle filter from `from` to `to` pixels: as wide as one source pixel when enlarging, or as
/// one output pixel when shrinking.
[[nodiscard]] std::vector<Mix> mixes(std::uint32_t from, std::uint32_t to) {
    const float ratio = static_cast<float>(from) / static_cast<float>(to);
    const float reach = std::max(ratio, 1.0F);
    std::vector<Mix> all(to);
    for (std::uint32_t i = 0; i < to; ++i) {
        const float centre = ((static_cast<float>(i) + 0.5F) * ratio) - 0.5F;
        const float last = std::min(std::floor(centre + reach), static_cast<float>(from) - 1.0F);
        Mix& mix = all.at(i);
        mix.first = static_cast<std::size_t>(std::max(std::ceil(centre - reach), 0.0F));
        float total = 0.0F;
        for (std::size_t source = mix.first; static_cast<float>(source) <= last; ++source) {
            const float weight =
                std::max(1.0F - (std::abs(static_cast<float>(source) - centre) / reach), 0.0F);
            mix.weights.push_back(weight);
            total += weight;
        }
        for (float& weight : mix.weights) {
            weight /= total;
        }
    }
    return all;
}

[[nodiscard]] std::uint8_t toByte(float value) noexcept {
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 255.0F)));
}

} // namespace

coil::Image resized(const coil::Image& image, std::uint32_t width, std::uint32_t height) {
    coil::Image out{width, height};
    if (image.width() == 0 || image.height() == 0 || width == 0 || height == 0) {
        return out;
    }
    // Columns first, into rows of the source's height; then rows.
    std::vector<Premultiplied> source(image.pixels().size());
    std::ranges::transform(image.pixels(), source.begin(), [](coil::Pixel pixel) {
        const float alpha = static_cast<float>(pixel.a) / 255.0F;
        return Premultiplied{.r = static_cast<float>(pixel.r) * alpha,
                             .g = static_cast<float>(pixel.g) * alpha,
                             .b = static_cast<float>(pixel.b) * alpha,
                             .a = alpha};
    });
    const std::vector<Mix> columns = mixes(image.width(), width);
    const std::vector<Mix> rows = mixes(image.height(), height);
    std::vector<Premultiplied> narrowed(std::size_t{width} * image.height());
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const Mix& mix = columns.at(x);
            Premultiplied& sum = narrowed.at((y * width) + x);
            std::size_t from = (y * image.width()) + mix.first;
            for (const float weight : mix.weights) {
                sum.add(source.at(from++), weight);
            }
        }
    }
    auto next = out.pixels().begin();
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const Mix& mix = rows.at(y);
            Premultiplied sum;
            std::size_t from = (mix.first * width) + x;
            for (const float weight : mix.weights) {
                sum.add(narrowed.at(from), weight);
                from += width;
            }
            const float scale = sum.a > 0.0F ? 1.0F / sum.a : 0.0F;
            *next++ = coil::Pixel{.r = toByte(sum.r * scale),
                                  .g = toByte(sum.g * scale),
                                  .b = toByte(sum.b * scale),
                                  .a = toByte(sum.a * 255.0F)};
        }
    }
    return out;
}

} // namespace material_editor
