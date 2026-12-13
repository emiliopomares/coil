#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>

namespace coil::image_spng {

/// Largest width or height accepted when decoding; larger images fail with InvalidArgument.
inline constexpr std::uint32_t kMaxPngSide = 16384;

/// Decodes a PNG (any colour type and bit depth, tRNS transparency applied) into straight-alpha
/// RGBA8 pixels, top row first. The samples are kept as stored: no gamma conversion.
/// InvalidArgument: empty, corrupt or truncated data, or a side larger than kMaxPngSide.
[[nodiscard]] foundation::Expected<foundation::Image> decodePng(std::span<const std::byte> bytes);

/// Reads the file at path and decodes it like decodePng.
/// NotFound: no such file. Unavailable: it exists but cannot be read.
[[nodiscard]] foundation::Expected<foundation::Image>
loadPngFile(const std::filesystem::path& path);

} // namespace coil::image_spng
