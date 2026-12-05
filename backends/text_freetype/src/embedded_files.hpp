#pragma once

#include <cstddef>
#include <span>
#include <string_view>

namespace coil::text_freetype::detail {

// Defined in sources generated at build time by cmake/embed_file.cmake (SPEC-0032 Q2).

/// fonts/Inter-Regular.ttf
[[nodiscard]] std::span<const std::byte> interRegularTtf() noexcept;
/// fonts/OFL.txt
[[nodiscard]] std::string_view interOflText() noexcept;

} // namespace coil::text_freetype::detail
