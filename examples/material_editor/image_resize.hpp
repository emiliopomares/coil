#pragma once

#include <coil/foundation/image.hpp>

#include <cstdint>

namespace material_editor {

/// `image` at `width` x `height` pixels: smooth when enlarged, and averaging everything it covers
/// when shrunk. Transparent pixels add no colour. Empty if either size or the image is empty.
[[nodiscard]] coil::Image resized(const coil::Image& image, std::uint32_t width,
                                  std::uint32_t height);

} // namespace material_editor
