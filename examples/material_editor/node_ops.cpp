#include "node_ops.hpp"

#include "image_library.hpp"
#include "material_graph.hpp"
#include "texture.hpp"

#include <coil/foundation/image.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <vector>

namespace material_editor {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

/// `value`'s place between the whole number below it and the next, 0 to 1.
[[nodiscard]] float fraction(float value) noexcept {
    return value - std::floor(value);
}

[[nodiscard]] constexpr Texel grey(float value) noexcept {
    return {.r = value, .g = value, .b = value};
}

/// A `side` x `side` texture whose texel (x, y) is `make(x, y)`.
template <typename Make>
[[nodiscard]] Texture filled(std::uint32_t side, const Make& make) {
    Texture out{side, side};
    auto next = out.texels().begin();
    for (std::uint32_t y = 0; y < side; ++y) {
        for (std::uint32_t x = 0; x < side; ++x) {
            *next++ = make(x, y);
        }
    }
    return out;
}

/// How far a UV map moves per texel around (x, y), for picking a picture's level: the shorter of
/// the steps to either side, so the jump where coordinates wrap does not count.
struct Footprint {
    float du = 0.0F;
    float dv = 0.0F;
};

[[nodiscard]] Footprint footprintAt(const Input& uv, std::uint32_t x, std::uint32_t y,
                                    std::uint32_t side) {
    const Texel here = uv.at(x, y);
    const auto step = [&here](Texel other) {
        return Footprint{.du = std::abs(other.r - here.r), .dv = std::abs(other.g - here.g)};
    };
    const Footprint across = step(uv.at(x + 1 < side ? x + 1 : x - 1, y));
    const Footprint down = step(uv.at(x, y + 1 < side ? y + 1 : y - 1));
    return {.du = std::max(across.du, down.du), .dv = std::max(across.dv, down.dv)};
}

[[nodiscard]] Texture image(const Input& uv, const Pyramid* picture, std::uint32_t side) {
    if (picture == nullptr || side < 2) {
        return Texture{side, side};
    }
    return filled(side, [&](std::uint32_t x, std::uint32_t y) {
        const Texel at = uv.at(x, y);
        const Footprint step = footprintAt(uv, x, y, side);
        return picture->sample(at.r, at.g, step.du, step.dv);
    });
}

[[nodiscard]] Texel checker(Texel uv, float squares) noexcept {
    const float column = std::floor(fraction(uv.r) * squares);
    const float row = std::floor(fraction(uv.g) * squares);
    return grey(std::fmod(column + row, 2.0F) == 0.0F ? 1.0F : 0.0F);
}

/// A repeatable random number in [0, 1) for a lattice point.
[[nodiscard]] float random(std::uint32_t x, std::uint32_t y) noexcept {
    std::uint32_t hash = (x * 374761393U) + (y * 668265263U) + 1274126177U;
    hash = (hash ^ (hash >> 13U)) * 1274126177U;
    hash ^= hash >> 16U;
    return static_cast<float>(hash & 0xFFFFFFU) / 16777216.0F;
}

/// Smooth noise with `cells` random points per side; it repeats after (u, v) = (1, 1).
[[nodiscard]] float valueNoise(float u, float v, std::uint32_t cells) noexcept {
    const auto count = static_cast<float>(cells);
    const float x = fraction(u) * count;
    const float y = fraction(v) * count;
    const auto x0 = static_cast<std::uint32_t>(x) % cells;
    const auto y0 = static_cast<std::uint32_t>(y) % cells;
    const std::uint32_t x1 = (x0 + 1) % cells;
    const std::uint32_t y1 = (y0 + 1) % cells;
    const auto smooth = [](float t) { return t * t * (3.0F - (2.0F * t)); };
    const float tx = smooth(fraction(x));
    const float ty = smooth(fraction(y));
    const float above = std::lerp(random(x0, y0), random(x1, y0), tx);
    const float below = std::lerp(random(x0, y1), random(x1, y1), tx);
    return std::lerp(above, below, ty);
}

/// `octaves` layers of noise, each twice as fine and half as strong as the one before.
[[nodiscard]] Texel noise(Texel uv, float scale, float octaves) noexcept {
    auto cells = static_cast<std::uint32_t>(scale);
    float strength = 1.0F;
    float sum = 0.0F;
    float total = 0.0F;
    for (int octave = 0; octave < static_cast<int>(octaves); ++octave) {
        sum += valueNoise(uv.r, uv.g, cells) * strength;
        total += strength;
        strength *= 0.5F;
        cells *= 2;
    }
    return grey(sum / total);
}

/// Black to white across the square along `degrees` (0: left to right, 90: top to bottom).
[[nodiscard]] Texel gradient(Texel uv, float degrees) noexcept {
    const float angle = degrees * kPi / 180.0F;
    const float x = std::cos(angle);
    const float y = std::sin(angle);
    const float along = ((fraction(uv.r) - 0.5F) * x) + ((fraction(uv.g) - 0.5F) * y);
    return grey(std::clamp((along / (std::abs(x) + std::abs(y))) + 0.5F, 0.0F, 1.0F));
}

[[nodiscard]] float level(float value, float black, float white, float gamma) noexcept {
    if (white <= black) {
        return value > black ? 1.0F : 0.0F;
    }
    const float stretched = std::clamp((value - black) / (white - black), 0.0F, 1.0F);
    return std::pow(stretched, 1.0F / gamma);
}

/// `uv` turned by `degrees` clockwise around the middle of the square.
[[nodiscard]] Texel rotated(Texel uv, float degrees) noexcept {
    const float angle = degrees * kPi / 180.0F;
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    const float x = uv.r - 0.5F;
    const float y = uv.g - 0.5F;
    // The picture turns clockwise when the coordinates it is read at turn the other way.
    return {.r = (x * c) + (y * s) + 0.5F, .g = (y * c) - (x * s) + 0.5F, .b = 0.0F};
}

// ---- The lit sphere ----

struct Vec {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
};

[[nodiscard]] constexpr Vec operator+(Vec a, Vec b) noexcept {
    return {.x = a.x + b.x, .y = a.y + b.y, .z = a.z + b.z};
}

[[nodiscard]] constexpr Vec operator*(Vec a, float k) noexcept {
    return {.x = a.x * k, .y = a.y * k, .z = a.z * k};
}

[[nodiscard]] constexpr float dot(Vec a, Vec b) noexcept {
    return (a.x * b.x) + (a.y * b.y) + (a.z * b.z);
}

[[nodiscard]] Vec normalized(Vec a) noexcept {
    const float length = std::sqrt(dot(a, a));
    return length > 0.0F ? a * (1.0F / length) : Vec{.z = 1.0F};
}

/// What the surface is like at one point.
struct SurfacePoint {
    Texel albedo; ///< Linear.
    float roughness = 0.5F;
    float metallic = 0.0F;
    Vec normal;
};

struct Light {
    Vec direction; ///< Towards the light, length 1.
    float strength = 1.0F;
};

[[nodiscard]] Texel toLinear(Texel value) noexcept {
    const Texel limited = saturate(value);
    return {.r = std::pow(limited.r, 2.2F),
            .g = std::pow(limited.g, 2.2F),
            .b = std::pow(limited.b, 2.2F)};
}

[[nodiscard]] Texel toDisplay(Texel value) noexcept {
    const Texel limited = saturate(value);
    return {.r = std::pow(limited.r, 1.0F / 2.2F),
            .g = std::pow(limited.g, 1.0F / 2.2F),
            .b = std::pow(limited.b, 1.0F / 2.2F)};
}

/// The light arriving from `direction` in the studio around the sphere: dark floor, bright
/// ceiling.
[[nodiscard]] float surroundings(Vec direction) noexcept {
    const float up = std::clamp((direction.y * 0.5F) + 0.5F, 0.0F, 1.0F);
    return 0.08F + (0.55F * up * up);
}

/// One light's diffuse and (GGX) specular reflection towards the viewer at +z.
[[nodiscard]] Texel reflected(const SurfacePoint& point, Texel specular, const Light& light) {
    const float facing = dot(point.normal, light.direction);
    if (facing <= 0.0F) {
        return {};
    }
    constexpr Vec kView{.z = 1.0F};
    const float viewing = std::max(point.normal.z, 0.05F);
    const Vec half = normalized(light.direction + kView);
    const float aligned = std::max(dot(point.normal, half), 0.0F);
    const float alpha = std::max(point.roughness * point.roughness, 0.02F);
    const float spread = (aligned * aligned * ((alpha * alpha) - 1.0F)) + 1.0F;
    const float highlights = (alpha * alpha) / (kPi * spread * spread);
    const float masking =
        0.25F / std::lerp(facing * viewing * 2.0F, facing + viewing, alpha) * 2.0F;
    const Texel diffuse = point.albedo * ((1.0F - point.metallic) / kPi);
    return (diffuse + (specular * (highlights * masking))) * (facing * light.strength);
}

[[nodiscard]] Texel lit(const SurfacePoint& point) {
    static constexpr std::array kLights{
        Light{.direction = {.x = -0.4767F, .y = 0.6674F, .z = 0.5721F}, .strength = 3.2F},
        Light{.direction = {.x = 0.8018F, .y = 0.2673F, .z = 0.5345F}, .strength = 0.7F}};
    const Texel specular = mix(grey(0.04F), point.albedo, point.metallic);
    const Vec mirrored = (point.normal * (2.0F * point.normal.z)) + Vec{.z = -1.0F};
    const float edge = std::pow(1.0F - std::clamp(point.normal.z, 0.0F, 1.0F), 5.0F);
    const Texel fresnel = mix(specular, grey(1.0F), edge * (1.0F - point.roughness));
    Texel sum = point.albedo * ((1.0F - point.metallic) * surroundings(point.normal));
    sum = sum + (fresnel * surroundings(mirrored));
    for (const Light& light : kLights) {
        sum = sum + reflected(point, specular, light);
    }
    return toDisplay(sum);
}

/// The normal map's value `map` applied to a sphere's normal (green points up).
[[nodiscard]] Vec bumped(Vec normal, Texel map) noexcept {
    const Vec tangent = normalized(Vec{.x = normal.z, .y = 0.0F, .z = -normal.x});
    const Vec up{.x = (normal.y * tangent.z) - (normal.z * tangent.y),
                 .y = (normal.z * tangent.x) - (normal.x * tangent.z),
                 .z = (normal.x * tangent.y) - (normal.y * tangent.x)};
    return normalized((tangent * ((map.r * 2.0F) - 1.0F)) + (up * ((map.g * 2.0F) - 1.0F)) +
                      (normal * ((map.b * 2.0F) - 1.0F)));
}

[[nodiscard]] std::uint8_t toByte(float value) noexcept {
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
}

} // namespace

Texture coordinates(std::uint32_t side) {
    const auto size = static_cast<float>(side);
    return filled(side, [size](std::uint32_t x, std::uint32_t y) {
        return Texel{.r = (static_cast<float>(x) + 0.5F) / size,
                     .g = (static_cast<float>(y) + 0.5F) / size,
                     .b = 0.0F};
    });
}

Texture evaluate(const Node& node, const std::vector<Input>& inputs, const Pyramid* picture,
                 std::uint32_t side) {
    const auto in = [&](std::size_t inlet, std::uint32_t x, std::uint32_t y) {
        return inputs.at(inlet).at(x, y);
    };
    const auto param = [&node](std::size_t index) { return node.params.at(index); };
    switch (node.kind) {
    case NodeKind::Image:
        return image(inputs.at(0), picture, side);
    case NodeKind::Color:
        return Texture{side, side, Texel{.r = param(0), .g = param(1), .b = param(2)}};
    case NodeKind::Checker:
        return filled(side, [&](auto x, auto y) { return checker(in(0, x, y), param(0)); });
    case NodeKind::Noise:
        return filled(side, [&](auto x, auto y) { return noise(in(0, x, y), param(0), param(1)); });
    case NodeKind::Gradient:
        return filled(side, [&](auto x, auto y) { return gradient(in(0, x, y), param(0)); });
    case NodeKind::Add:
        return filled(
            side, [&](auto x, auto y) { return saturate(in(0, x, y) + (in(1, x, y) * param(0))); });
    case NodeKind::Multiply:
        return filled(side, [&](auto x, auto y) {
            const Texel a = in(0, x, y);
            return mix(a, a * in(1, x, y), param(0));
        });
    case NodeKind::Mix:
        return filled(side, [&](auto x, auto y) {
            return mix(in(0, x, y), in(1, x, y), param(0) * luminance(in(2, x, y)));
        });
    case NodeKind::Invert:
        return filled(side, [&](auto x, auto y) { return grey(1.0F) + (in(0, x, y) * -1.0F); });
    case NodeKind::Levels:
        return filled(side, [&](auto x, auto y) {
            const Texel a = in(0, x, y);
            return Texel{.r = level(a.r, param(0), param(1), param(2)),
                         .g = level(a.g, param(0), param(1), param(2)),
                         .b = level(a.b, param(0), param(1), param(2))};
        });
    case NodeKind::TileOffset:
        return filled(side, [&](auto x, auto y) {
            const Texel uv = in(0, x, y);
            return Texel{
                .r = (uv.r * param(0)) + param(2), .g = (uv.g * param(1)) + param(3), .b = 0.0F};
        });
    case NodeKind::Rotate:
        return filled(side, [&](auto x, auto y) { return rotated(in(0, x, y), param(0)); });
    case NodeKind::Warp:
        return filled(side, [&](auto x, auto y) {
            const Texel uv = in(0, x, y);
            const Texel map = in(1, x, y);
            return Texel{.r = uv.r + ((map.r - 0.5F) * param(0)),
                         .g = uv.g + ((map.g - 0.5F) * param(0)),
                         .b = 0.0F};
        });
    case NodeKind::Coordinates:
    case NodeKind::Material:
        break;
    }
    return coordinates(side);
}

coil::Image renderMaterial(const Node& node, const std::vector<Input>& inputs, std::uint32_t side) {
    coil::Image out{side, side};
    const float middle = static_cast<float>(side) / 2.0F;
    const float radius = middle - 2.0F;
    if (radius <= 0.0F) {
        return out;
    }
    auto next = out.pixels().begin();
    for (std::uint32_t row = 0; row < side; ++row) {
        for (std::uint32_t column = 0; column < side; ++column, ++next) {
            float x = (static_cast<float>(column) + 0.5F - middle) / radius;
            float y = (middle - static_cast<float>(row) - 0.5F) / radius;
            const float distance = std::sqrt((x * x) + (y * y));
            const float coverage = std::clamp(((1.0F - distance) * radius) + 0.5F, 0.0F, 1.0F);
            if (coverage <= 0.0F) {
                continue;
            }
            if (distance > 0.999F) { // The outermost, partly covered ring: shade its rim.
                x *= 0.999F / distance;
                y *= 0.999F / distance;
            }
            const Vec normal{.x = x, .y = y, .z = std::sqrt(1.0F - (x * x) - (y * y))};
            const float u = 0.5F + (std::atan2(normal.x, normal.z) / kPi);
            const float v = std::acos(normal.y) / kPi;
            const auto in = [&](std::size_t inlet) { return inputs.at(inlet).sample(u, v); };
            const Texel color = lit(SurfacePoint{
                .albedo = toLinear(in(0)),
                .roughness = std::clamp(node.params.at(0) * luminance(in(1)), 0.0F, 1.0F),
                .metallic = std::clamp(node.params.at(1) * luminance(in(2)), 0.0F, 1.0F),
                .normal = bumped(normal, in(3))});
            *next = coil::Pixel{.r = toByte(color.r),
                                .g = toByte(color.g),
                                .b = toByte(color.b),
                                .a = toByte(coverage)};
        }
    }
    return out;
}

coil::Image uvImage(const Texture& texture) {
    Texture shown = texture;
    for (Texel& texel : shown.texels()) {
        texel = {.r = fraction(texel.r), .g = fraction(texel.g), .b = 0.0F};
    }
    return toImage(shown);
}

std::vector<Input> inputsOf(const Node& node, const MaterialGraph& graph, const Texture& plain,
                            const std::function<const Texture*(NodeId)>& outputOf) {
    const NodeSpec spec = nodeSpec(node.kind);
    std::vector<Input> inputs;
    inputs.reserve(spec.inlets.size());
    for (const InletSpec& inlet : spec.inlets) {
        Input input{.texture = nullptr, .fallback = inlet.fallback};
        if (const std::optional<Link> link = graph.linkInto(node.id, inputs.size())) {
            input.texture = outputOf(link->from);
        } else if (inlet.type == ValueType::Uv) {
            input.texture = &plain;
        }
        inputs.push_back(input);
    }
    return inputs;
}

const Pyramid* pyramidOf(const Node& node, const ImageLibrary& library) noexcept {
    const Picture* const picture = library.find(node.image);
    return picture != nullptr ? &picture->pyramid : nullptr;
}

coil::Image pictureOf(const Node& node, const Texture& output) {
    return nodeSpec(node.kind).outlet == ValueType::Uv ? uvImage(output) : toImage(output);
}

} // namespace material_editor
