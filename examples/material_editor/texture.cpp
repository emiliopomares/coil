#include "texture.hpp"

#include <coil/foundation/image.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace material_editor {

namespace {

/// `value` brought into [0, size) by repeating.
[[nodiscard]] std::uint32_t wrapped(float value, std::uint32_t size) noexcept {
    const auto count = static_cast<float>(size);
    const float inside = value - (std::floor(value / count) * count);
    return std::min(static_cast<std::uint32_t>(inside), size - 1);
}

/// `texture` at half its size, rounded up.
[[nodiscard]] Texture halved(const Texture& texture) {
    Texture out{(texture.width() + 1) / 2, (texture.height() + 1) / 2};
    auto next = out.texels().begin();
    for (std::uint32_t y = 0; y < out.height(); ++y) {
        const std::uint32_t y0 = y * 2;
        const std::uint32_t y1 = std::min(y0 + 1, texture.height() - 1);
        for (std::uint32_t x = 0; x < out.width(); ++x) {
            const std::uint32_t x0 = x * 2;
            const std::uint32_t x1 = std::min(x0 + 1, texture.width() - 1);
            *next++ = (texture.at(x0, y0) + texture.at(x1, y0) + texture.at(x0, y1) +
                       texture.at(x1, y1)) *
                      0.25F;
        }
    }
    return out;
}

[[nodiscard]] std::uint8_t toByte(float value) noexcept {
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

} // namespace

Texel saturate(Texel value) noexcept {
    return {.r = std::clamp(value.r, 0.0F, 1.0F),
            .g = std::clamp(value.g, 0.0F, 1.0F),
            .b = std::clamp(value.b, 0.0F, 1.0F)};
}

float luminance(Texel value) noexcept {
    return (0.2126F * value.r) + (0.7152F * value.g) + (0.0722F * value.b);
}

Texture::Texture(std::uint32_t width, std::uint32_t height, Texel fill)
    : m_width(width)
    , m_height(height)
    , m_texels(std::size_t{width} * height, fill) {}

Texel Texture::at(std::uint32_t x, std::uint32_t y) const {
    return m_texels.at((std::size_t{y} * m_width) + x);
}

Texel Texture::sample(float u, float v) const {
    if (empty() || !std::isfinite(u) || !std::isfinite(v)) {
        return {};
    }
    const float x = (u * static_cast<float>(m_width)) - 0.5F;
    const float y = (v * static_cast<float>(m_height)) - 0.5F;
    const float left = std::floor(x);
    const float top = std::floor(y);
    const std::uint32_t x0 = wrapped(left, m_width);
    const std::uint32_t x1 = wrapped(left + 1.0F, m_width);
    const std::uint32_t y0 = wrapped(top, m_height);
    const std::uint32_t y1 = wrapped(top + 1.0F, m_height);
    const Texel above = mix(at(x0, y0), at(x1, y0), x - left);
    const Texel below = mix(at(x0, y1), at(x1, y1), x - left);
    return mix(above, below, y - top);
}

Pyramid::Pyramid(const coil::Image& image) {
    if (image.width() == 0 || image.height() == 0) {
        return;
    }
    Texture full{image.width(), image.height()};
    std::ranges::transform(image.pixels(), full.texels().begin(), [](coil::Pixel pixel) {
        const float alpha = static_cast<float>(pixel.a) / 255.0F;
        return Texel{.r = static_cast<float>(pixel.r) / 255.0F,
                     .g = static_cast<float>(pixel.g) / 255.0F,
                     .b = static_cast<float>(pixel.b) / 255.0F} *
               alpha;
    });
    m_levels.push_back(std::move(full));
    while (m_levels.back().width() > 1 || m_levels.back().height() > 1) {
        m_levels.push_back(halved(m_levels.back()));
    }
}

Texel Pyramid::sample(float u, float v, float du, float dv) const {
    if (empty()) {
        return {};
    }
    const Texture& full = m_levels.front();
    const float covered = std::max(std::abs(du) * static_cast<float>(full.width()),
                                   std::abs(dv) * static_cast<float>(full.height()));
    std::size_t level = 0;
    if (std::isfinite(covered) && covered > 1.0F) {
        level = std::min(static_cast<std::size_t>(std::lround(std::log2(covered))),
                         m_levels.size() - 1);
    }
    return m_levels.at(level).sample(u, v);
}

coil::Image toImage(const Texture& texture) {
    coil::Image image{texture.width(), texture.height()};
    std::ranges::transform(texture.texels(), image.pixels().begin(), [](Texel texel) {
        return coil::Pixel{
            .r = toByte(texel.r), .g = toByte(texel.g), .b = toByte(texel.b), .a = 255};
    });
    return image;
}

} // namespace material_editor
