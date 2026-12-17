#pragma once

#include <coil/render/color.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace coil::widgets {

/// A colour as people choose one. A grey has no hue, and black no saturation either: they are 0.
struct Hsv {
    float hue = 0.0F;        ///< In degrees, from 0 to below 360.
    float saturation = 0.0F; ///< In [0, 1].
    float value = 0.0F;      ///< In [0, 1].

    friend bool operator==(const Hsv&, const Hsv&) = default;
};

/// The alpha is left out, and components beyond [0, 1] are limited to it.
[[nodiscard]] Hsv toHsv(render::Color color) noexcept;

[[nodiscard]] render::Color toColor(Hsv hsv, float alpha = 1.0F) noexcept;

/// "#RRGGBB", or "#RRGGBBAA".
[[nodiscard]] std::string hexOf(render::Color color, bool withAlpha);

/// The colour that "RGB", "RRGGBB" or "RRGGBBAA" stands for, with or without a "#" and spaces
/// around it.
[[nodiscard]] std::optional<render::Color> parseHex(std::string_view text) noexcept;

} // namespace coil::widgets
