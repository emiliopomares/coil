#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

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

/// Encodes `image`, whose pixels are straight-alpha RGBA8, as a PNG that decodePng turns back into
/// the same image. InvalidArgument: it is empty.
[[nodiscard]] foundation::Expected<std::vector<std::byte>>
encodePng(const foundation::Image& image);

/// Writes `image` to the file at path like encodePng. If it fails, a file that was there is left as
/// it was. Unavailable: the file cannot be written.
[[nodiscard]] foundation::Expected<void> savePngFile(const std::filesystem::path& path,
                                                     const foundation::Image& image);

} // namespace coil::image_spng
