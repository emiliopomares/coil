#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace coil::render::testing {

namespace {

constexpr std::uint32_t kMaxCodePoint = 0x10FFFFU;
constexpr std::uint32_t kSurrogateFirst = 0xD800U;
constexpr std::uint32_t kSurrogateLast = 0xDFFFU;

/// One decoded code point, the byte offset where it starts and its length in bytes.
struct CodePoint {
    std::uint32_t value = 0;
    std::uint32_t offset = 0;
    std::size_t length = 0;
};

/// The length of the sequence a lead byte starts, and the bits it carries; nullopt for a byte that
/// cannot start a sequence.
struct Lead {
    std::size_t length = 0;
    std::uint32_t bits = 0;
};

std::optional<Lead> leadOf(unsigned char byte) {
    if (byte < 0x80U) {
        return Lead{.length = 1, .bits = byte};
    }
    if ((byte & 0xE0U) == 0xC0U) {
        return Lead{.length = 2, .bits = byte & 0x1FU};
    }
    if ((byte & 0xF0U) == 0xE0U) {
        return Lead{.length = 3, .bits = byte & 0x0FU};
    }
    if ((byte & 0xF8U) == 0xF0U) {
        return Lead{.length = 4, .bits = byte & 0x07U};
    }
    return std::nullopt;
}

/// The smallest code point a sequence of `length` bytes may encode (shorter forms are overlong).
std::uint32_t minimumFor(std::size_t length) {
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

bool isScalarValue(std::uint32_t value) {
    return value <= kMaxCodePoint && (value < kSurrogateFirst || value > kSurrogateLast);
}

/// Decodes the sequence starting at `offset`; nullopt if it is not valid UTF-8.
std::optional<CodePoint> decodeAt(std::string_view text, std::size_t offset) {
    const std::optional<Lead> lead = leadOf(static_cast<unsigned char>(text.at(offset)));
    if (!lead || offset + lead->length > text.size()) {
        return std::nullopt;
    }
    std::uint32_t value = lead->bits;
    for (std::size_t i = 1; i < lead->length; ++i) {
        const auto byte = static_cast<unsigned char>(text.at(offset + i));
        if ((byte & 0xC0U) != 0x80U) {
            return std::nullopt;
        }
        value = (value << 6U) | (byte & 0x3FU);
    }
    if (value < minimumFor(lead->length) || !isScalarValue(value)) {
        return std::nullopt;
    }
    return CodePoint{
        .value = value, .offset = static_cast<std::uint32_t>(offset), .length = lead->length};
}

/// The code points of `text`, or nullopt if it is not valid UTF-8 (SPEC-0031 §4.3).
std::optional<std::vector<CodePoint>> decode(std::string_view text) {
    std::vector<CodePoint> result;
    std::size_t offset = 0;
    while (offset < text.size()) {
        const std::optional<CodePoint> next = decodeAt(text, offset);
        if (!next) {
            return std::nullopt;
        }
        result.push_back(*next);
        offset += next->length;
    }
    return result;
}

bool isValidSize(float size) {
    return std::isfinite(size) && size > 0.0F;
}

bool isValidDesc(const FakeFontDesc& desc) {
    return std::isfinite(desc.advance) && std::isfinite(desc.ascent) &&
           std::isfinite(desc.descent) && std::isfinite(desc.lineGap) && desc.advance > 0.0F &&
           desc.ascent > 0.0F && desc.descent >= 0.0F && desc.lineGap >= 0.0F;
}

/// Rule 12: whitespace glyphs are empty.
bool isWhitespace(std::uint32_t codePoint) {
    return (codePoint >= 0x09U && codePoint <= 0x0DU) || codePoint == 0x20U || codePoint == 0xA0U;
}

/// ceil(value) as a pixel count.
std::uint32_t pixelsUp(float value) {
    return static_cast<std::uint32_t>(std::ceil(value));
}

} // namespace

FontId FakeTextEngine::addFont(const FakeFontDesc& desc) {
    COIL_EXPECTS(isValidDesc(desc));
    m_fonts.push_back(desc);
    return FontId{m_fonts.size()};
}

Expected<FontId> FakeTextEngine::loadFont(std::span<const std::byte> /*data*/) {
    return makeUnexpected(ErrorCode::InvalidArgument, "the fake text engine reads no font files");
}

Expected<FontMetrics> FakeTextEngine::metrics(FontId font, float size) const {
    const Expected<FakeFontDesc> desc = find(font, size);
    if (!desc) {
        return std::unexpected(desc.error());
    }
    return FontMetrics{.ascent = desc->ascent * size,
                       .descent = desc->descent * size,
                       .lineGap = desc->lineGap * size};
}

Expected<ShapedRun> FakeTextEngine::shape(FontId font, float size, std::string_view utf8) const {
    const Expected<FakeFontDesc> desc = find(font, size);
    if (!desc) {
        return std::unexpected(desc.error());
    }
    const std::optional<std::vector<CodePoint>> codePoints = decode(utf8);
    if (!codePoints) {
        return makeUnexpected(ErrorCode::InvalidArgument, "text is not valid UTF-8");
    }
    const float advance = desc->advance * size;
    ShapedRun run{.font = font, .size = size, .glyphs = {}, .advance = 0.0F};
    run.glyphs.reserve(codePoints->size());
    for (const CodePoint& codePoint : *codePoints) {
        const float x = static_cast<float>(run.glyphs.size()) * advance;
        run.glyphs.push_back(ShapedGlyph{.glyph = GlyphId{codePoint.value},
                                         .position = {.x = x, .y = 0.0F},
                                         .advance = advance,
                                         .cluster = codePoint.offset});
    }
    run.advance = static_cast<float>(run.glyphs.size()) * advance;
    return run;
}

Expected<GlyphBitmap> FakeTextEngine::rasterize(FontId font, GlyphId glyph, float pixelSize) const {
    const Expected<FakeFontDesc> desc = find(font, pixelSize);
    if (!desc) {
        return std::unexpected(desc.error());
    }
    if (!isScalarValue(glyph.value)) {
        return makeUnexpected(ErrorCode::NotFound, "the fake font has no such glyph");
    }
    if (isWhitespace(glyph.value)) {
        return GlyphBitmap{};
    }
    const std::uint32_t width = pixelsUp(desc->advance * pixelSize);
    const std::uint32_t above = pixelsUp(desc->ascent * pixelSize);
    const std::uint32_t height = above + pixelsUp(desc->descent * pixelSize);
    return GlyphBitmap{.width = width,
                       .height = height,
                       .left = 0,
                       .top = static_cast<std::int32_t>(above),
                       .coverage = std::vector<std::uint8_t>(
                           static_cast<std::size_t>(width) * height, std::uint8_t{255})};
}

Expected<FakeFontDesc> FakeTextEngine::find(FontId font, float size) const {
    if (font.value == 0 || font.value > m_fonts.size()) {
        return makeUnexpected(ErrorCode::NotFound, "unknown font");
    }
    if (!isValidSize(size)) {
        return makeUnexpected(ErrorCode::InvalidArgument, "size must be finite and > 0");
    }
    return m_fonts.at(font.value - 1);
}

} // namespace coil::render::testing
