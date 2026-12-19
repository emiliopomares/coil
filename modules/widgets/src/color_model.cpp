#include <coil/render/color.hpp>
#include <coil/widgets/color_model.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

namespace coil::widgets {

namespace {

constexpr float kTurn = 360.0F;
constexpr float kSixth = 60.0F;

unsigned byteOf(float component) noexcept {
    return static_cast<unsigned>(std::lround(std::clamp(component, 0.0F, 1.0F) * 255.0F));
}

std::string_view trimmed(std::string_view text) noexcept {
    while (text.starts_with(' ') || text.starts_with('\t')) {
        text.remove_prefix(1);
    }
    while (text.ends_with(' ') || text.ends_with('\t')) {
        text.remove_suffix(1);
    }
    return text;
}

} // namespace

Hsv toHsv(render::Color color) noexcept {
    const float r = std::clamp(color.r, 0.0F, 1.0F);
    const float g = std::clamp(color.g, 0.0F, 1.0F);
    const float b = std::clamp(color.b, 0.0F, 1.0F);
    const float top = std::max({r, g, b});
    const float range = top - std::min({r, g, b});
    Hsv hsv{.hue = 0.0F, .saturation = 0.0F, .value = top};
    if (range <= 0.0F) {
        return hsv;
    }
    hsv.saturation = range / top;
    float sixths = 0.0F;
    if (top == r) {
        sixths = (g - b) / range;
    } else if (top == g) {
        sixths = 2.0F + ((b - r) / range);
    } else {
        sixths = 4.0F + ((r - g) / range);
    }
    hsv.hue = sixths * kSixth;
    if (hsv.hue < 0.0F) {
        hsv.hue += kTurn;
    }
    return hsv;
}

render::Color toColor(Hsv hsv, float alpha) noexcept {
    const auto component = [&hsv](float shift) {
        const float at = std::fmod(shift + (hsv.hue / kSixth), 6.0F);
        const float share = std::clamp(std::min(at, 4.0F - at), 0.0F, 1.0F);
        return hsv.value * (1.0F - (hsv.saturation * share));
    };
    return {.r = component(5.0F), .g = component(3.0F), .b = component(1.0F), .a = alpha};
}

std::string hexOf(render::Color color, bool withAlpha) {
    std::string text =
        std::format("#{:02X}{:02X}{:02X}", byteOf(color.r), byteOf(color.g), byteOf(color.b));
    if (withAlpha) {
        text += std::format("{:02X}", byteOf(color.a));
    }
    return text;
}

std::optional<render::Color> parseHex(std::string_view text) noexcept {
    std::string_view digits = trimmed(text);
    if (digits.starts_with('#')) {
        digits.remove_prefix(1);
    }
    std::uint32_t bits = 0;
    const char* const digitsEnd = digits.data() + digits.size();
    const auto [end, error] = std::from_chars(digits.data(), digitsEnd, bits, 16);
    if (error != std::errc{} || end != digitsEnd) {
        return std::nullopt;
    }
    switch (digits.size()) {
    case 3: { // Each digit stands for two.
        const std::uint32_t r = (bits >> 8U) & 0xFU;
        const std::uint32_t g = (bits >> 4U) & 0xFU;
        const std::uint32_t b = bits & 0xFU;
        return render::Color::fromHex((r * 0x11000000U) | (g * 0x110000U) | (b * 0x1100U) | 0xFFU);
    }
    case 6:
        return render::Color::fromHex((bits << 8U) | 0xFFU);
    case 8:
        return render::Color::fromHex(bits);
    default:
        return std::nullopt;
    }
}

} // namespace coil::widgets
