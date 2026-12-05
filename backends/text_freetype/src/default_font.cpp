#include "embedded_files.hpp"

#include <coil/text_freetype/freetype_text_engine.hpp>

#include <cstddef>
#include <span>
#include <string_view>

namespace coil::text_freetype {

std::span<const std::byte> defaultFontData() noexcept {
    return detail::interRegularTtf();
}

std::string_view defaultFontLicense() noexcept {
    return detail::interOflText();
}

} // namespace coil::text_freetype
