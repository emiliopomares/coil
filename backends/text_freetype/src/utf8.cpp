#include "utf8.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace coil::text_freetype::detail {

namespace {

/// The length of the sequence a lead byte starts and the bits it carries; length 0 for a byte
/// that cannot start one.
struct Lead {
    std::size_t length = 0;
    std::uint32_t bits = 0;
};

Lead leadOf(unsigned char byte) noexcept {
    if (byte < 0x80U) {
        return {.length = 1, .bits = byte};
    }
    if ((byte & 0xE0U) == 0xC0U) {
        return {.length = 2, .bits = byte & 0x1FU};
    }
    if ((byte & 0xF0U) == 0xE0U) {
        return {.length = 3, .bits = byte & 0x0FU};
    }
    if ((byte & 0xF8U) == 0xF0U) {
        return {.length = 4, .bits = byte & 0x07U};
    }
    return {};
}

/// The smallest code point a sequence of `length` bytes may encode (shorter forms are overlong).
std::uint32_t minimumFor(std::size_t length) noexcept {
    switch (length) {
    case 2:
        return 0x80U;
    case 3:
        return 0x800U;
    case 4:
        return 0x10000U;
    default:
        return 0U;
    }
}

bool isScalarValue(std::uint32_t value) noexcept {
    return value <= 0x10FFFFU && (value < 0xD800U || value > 0xDFFFU);
}

/// The length of the valid sequence starting at `offset`, or 0 if it is invalid.
std::size_t sequenceAt(std::string_view text, std::size_t offset) {
    const Lead lead = leadOf(static_cast<unsigned char>(text.at(offset)));
    if (lead.length == 0 || lead.length > text.size() - offset) {
        return 0;
    }
    std::uint32_t value = lead.bits;
    for (std::size_t i = 1; i < lead.length; ++i) {
        const auto byte = static_cast<unsigned char>(text.at(offset + i));
        if ((byte & 0xC0U) != 0x80U) {
            return 0;
        }
        value = (value << 6U) | (byte & 0x3FU);
    }
    if (value < minimumFor(lead.length) || !isScalarValue(value)) {
        return 0;
    }
    return lead.length;
}

} // namespace

bool isValidUtf8(std::string_view text) {
    std::size_t offset = 0;
    while (offset < text.size()) {
        const std::size_t length = sequenceAt(text, offset);
        if (length == 0) {
            return false;
        }
        offset += length;
    }
    return true;
}

} // namespace coil::text_freetype::detail
