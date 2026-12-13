#include "footage.hpp"

#include <coil/foundation/image.hpp>
#include <coil/render/color.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace video_editor {

namespace {

struct Rgb {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
};

Rgb mix(Rgb a, Rgb b, float t) {
    return Rgb{
        .r = a.r + ((b.r - a.r) * t), .g = a.g + ((b.g - a.g) * t), .b = a.b + ((b.b - a.b) * t)};
}

Rgb add(Rgb a, Rgb b, float k) {
    return Rgb{.r = a.r + (b.r * k), .g = a.g + (b.g * k), .b = a.b + (b.b * k)};
}

float fract(float value) {
    return value - std::floor(value);
}

/// A repeatable pseudo-random value in [0, 1) for `n`.
float hash(std::uint32_t n) {
    n = (n ^ 61U) ^ (n >> 16U);
    n *= 9U;
    n ^= n >> 4U;
    n *= 0x27D4EB2DU;
    n ^= n >> 15U;
    return static_cast<float>(n & 0xFFFFU) / 65536.0F;
}

/// The pixel at (u, v) in [0, 1] of a frame `t` seconds in; `aspect` is width / height.
Rgb sunset(float u, float v, float t, float aspect) {
    constexpr float kHorizon = 0.62F;
    if (v < kHorizon) {
        const float k = v / kHorizon;
        const Rgb sky = mix(Rgb{.r = 0.18F, .g = 0.08F, .b = 0.35F},
                            Rgb{.r = 1.0F, .g = 0.55F, .b = 0.25F}, k * k);
        const float dx = (u - 0.5F) * aspect;
        const float dy = v - (0.40F + (0.02F * t));
        const float distance = std::hypot(dx, dy);
        if (distance < 0.09F) {
            return Rgb{.r = 1.0F, .g = 0.86F, .b = 0.58F};
        }
        return add(sky, Rgb{.r = 1.0F, .g = 0.5F, .b = 0.2F}, 0.35F * std::exp(-distance * 8.0F));
    }
    const float depth = (v - kHorizon) / (1.0F - kHorizon);
    Rgb sea = mix(Rgb{.r = 0.15F, .g = 0.12F, .b = 0.30F}, Rgb{.r = 0.05F, .g = 0.07F, .b = 0.18F},
                  depth);
    const bool inPath = std::abs(u - 0.5F) < 0.07F * (1.0F + (2.0F * depth));
    if (inPath && std::sin((v * 90.0F) - (t * 4.0F) + (u * 20.0F)) > 0.3F) {
        sea = add(sea, Rgb{.r = 0.9F, .g = 0.5F, .b = 0.3F}, 0.6F * (1.0F - depth));
    }
    return sea;
}

Rgb ocean(float u, float v, float t) {
    constexpr float kHorizon = 0.35F;
    if (v < kHorizon) {
        return mix(Rgb{.r = 0.75F, .g = 0.85F, .b = 0.95F}, Rgb{.r = 0.55F, .g = 0.75F, .b = 0.9F},
                   v / kHorizon);
    }
    const float depth = (v - kHorizon) / (1.0F - kHorizon);
    Rgb sea = mix(Rgb{.r = 0.05F, .g = 0.32F, .b = 0.52F}, Rgb{.r = 0.02F, .g = 0.14F, .b = 0.30F},
                  depth);
    const float wave = (std::sin((u * 18.0F) + (v * 60.0F) - (t * 2.5F)) * 0.5F) + 0.5F;
    sea = add(sea, Rgb{.r = 1.0F, .g = 1.0F, .b = 1.0F}, 0.12F * wave);
    if (wave > 0.93F) {
        sea = mix(sea, Rgb{.r = 0.95F, .g = 0.97F, .b = 1.0F}, 0.6F);
    }
    return sea;
}

float hillAt(float u) {
    return 0.55F + (0.08F * std::sin((u * 3.1F) + 0.5F));
}

Rgb forest(float u, float v, float t) {
    Rgb color{.r = 0.6F, .g = 0.8F, .b = 0.95F};
    const float hill = hillAt(u);
    if (v > hill) {
        color = mix(Rgb{.r = 0.14F, .g = 0.38F, .b = 0.16F}, Rgb{.r = 0.06F, .g = 0.2F, .b = 0.08F},
                    (v - hill) / (1.0F - hill));
    }
    constexpr int kTrees = 10;
    for (int k = 0; k < kTrees; ++k) {
        const float x = ((static_cast<float>(k) + 0.5F) / kTrees) +
                        (0.02F * std::sin(static_cast<float>(k) * 7.0F));
        const float base = hillAt(x) + 0.02F;
        const float apex = base - 0.27F;
        if (v > apex && v < base && std::abs(u - x) < (v - apex) / (base - apex) * 0.045F) {
            color = Rgb{.r = 0.05F, .g = 0.2F, .b = 0.09F};
        }
    }
    if (std::sin(((u + (v * 0.5F)) * 12.0F) - (t * 0.8F)) > 0.75F) {
        color = add(color, Rgb{.r = 1.0F, .g = 0.95F, .b = 0.7F}, 0.15F);
    }
    return color;
}

Rgb neon(float u, float v, float t) {
    constexpr float kStreet = 0.62F;
    Rgb color{.r = 0.03F, .g = 0.02F, .b = 0.08F};
    if (v > kStreet && fract((v * 20.0F) - (t * 2.0F)) < 0.08F) {
        return Rgb{.r = 0.6F, .g = 0.1F, .b = 0.5F};
    }
    constexpr int kTowers = 12;
    for (int k = 0; k < kTowers; ++k) {
        const auto index = static_cast<std::uint32_t>(k);
        const float speed = 0.05F * static_cast<float>(1 + (k % 3));
        const float x = fract((hash(index) * 3.0F) + (t * speed));
        const float height = 0.2F + (0.3F * hash(index + 100U));
        if (v < kStreet && v > kStreet - height && std::abs(u - x) < 0.03F) {
            const bool cyan = k % 2 == 0;
            color = cyan ? Rgb{.r = 0.1F, .g = 0.85F, .b = 1.0F}
                         : Rgb{.r = 1.0F, .g = 0.2F, .b = 0.75F};
            if (fract(v * 40.0F) < 0.3F && std::abs(u - x) < 0.018F) {
                color = mix(color, Rgb{.r = 1.0F, .g = 1.0F, .b = 0.85F}, 0.7F);
            }
        }
    }
    return color;
}

std::uint8_t toByte(float value) {
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

} // namespace

std::string_view titleOf(Footage footage) noexcept {
    switch (footage) {
    case Footage::Sunset:
        return "Sunset";
    case Footage::Ocean:
        return "Ocean";
    case Footage::Forest:
        return "Forest";
    case Footage::Neon:
        return "Neon";
    case Footage::Voiceover:
        return "Voiceover";
    case Footage::Music:
        return "Music";
    case Footage::Still:
        return "Still";
    }
    return "";
}

bool isVideo(Footage footage) noexcept {
    return footage != Footage::Voiceover && footage != Footage::Music;
}

std::array<coil::render::Color, 2> paletteOf(Footage footage) noexcept {
    using coil::render::Color;
    switch (footage) {
    case Footage::Sunset:
        return {Color::fromHex(0x5B2A86FFU), Color::fromHex(0xF08A4BFFU)};
    case Footage::Ocean:
        return {Color::fromHex(0x0B4F6CFFU), Color::fromHex(0x4FB3D9FFU)};
    case Footage::Forest:
        return {Color::fromHex(0x1E4D2BFFU), Color::fromHex(0x7CB342FFU)};
    case Footage::Neon:
        return {Color::fromHex(0x8E24AAFFU), Color::fromHex(0x00BCD4FFU)};
    case Footage::Voiceover:
        return {Color::fromHex(0x1B5E20FFU), Color::fromHex(0x43A047FFU)};
    case Footage::Music:
        return {Color::fromHex(0x0D47A1FFU), Color::fromHex(0x1E88E5FFU)};
    case Footage::Still:
        return {Color::fromHex(0x3A3A48FFU), Color::fromHex(0x6A6A7AFFU)};
    }
    return {Color::fromHex(0x000000FFU), Color::fromHex(0x000000FFU)};
}

coil::Image renderFootage(Footage footage, double seconds, std::uint32_t width,
                          std::uint32_t height) {
    coil::Image image{width, height};
    if (width == 0 || height == 0) {
        return image;
    }
    const auto t = static_cast<float>(seconds);
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    auto out = image.pixels().begin();
    for (std::uint32_t y = 0; y < height; ++y) {
        const float v = (static_cast<float>(y) + 0.5F) / static_cast<float>(height);
        for (std::uint32_t x = 0; x < width; ++x) {
            const float u = (static_cast<float>(x) + 0.5F) / static_cast<float>(width);
            Rgb color;
            switch (footage) {
            case Footage::Sunset:
                color = sunset(u, v, t, aspect);
                break;
            case Footage::Ocean:
                color = ocean(u, v, t);
                break;
            case Footage::Forest:
                color = forest(u, v, t);
                break;
            case Footage::Neon:
                color = neon(u, v, t);
                break;
            case Footage::Voiceover:
            case Footage::Music:
            case Footage::Still:
                break;
            }
            *out++ = coil::Pixel{
                .r = toByte(color.r), .g = toByte(color.g), .b = toByte(color.b), .a = 255};
        }
    }
    return image;
}

std::vector<float> loudness(Footage footage, double seconds, std::size_t count) {
    std::vector<float> levels(count, 0.0F);
    if (isVideo(footage) || count == 0) {
        return levels;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto t = static_cast<float>(seconds * (static_cast<double>(i) + 0.5) /
                                          static_cast<double>(count));
        const float noise = hash(static_cast<std::uint32_t>(i) * 7919U) * 0.15F;
        float level = 0.0F;
        if (footage == Footage::Voiceover) {
            const float phrase = std::max(0.0F, std::sin(t * 0.9F));
            level = (std::abs(std::sin(t * 7.0F)) * phrase * 0.8F) + noise;
        } else {
            level = 0.35F + (0.5F * std::exp(-fract(t * 2.0F) * 6.0F)) + noise;
        }
        levels.at(i) = std::clamp(level, 0.0F, 1.0F);
    }
    return levels;
}

} // namespace video_editor
