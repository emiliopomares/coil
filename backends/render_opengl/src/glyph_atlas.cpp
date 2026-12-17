#include "glyph_atlas.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/text.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace coil::render_opengl::detail {

namespace {

/// The components of `pixels`: r, g, b and a of the first, then of the next.
std::vector<std::uint8_t> componentsOf(const std::vector<Pixel>& pixels) {
    std::vector<std::uint8_t> components;
    components.reserve(pixels.size() * 4);
    for (const Pixel pixel : pixels) {
        components.insert(components.end(), {pixel.r, pixel.g, pixel.b, pixel.a});
    }
    return components;
}

} // namespace

std::size_t GlyphAtlas::KeyHash::operator()(const Key& key) const noexcept {
    std::size_t hash = std::hash<std::uint64_t>{}(key.font);
    const auto mix = [&hash](std::size_t value) {
        hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6U) + (hash >> 2U);
    };
    mix(std::hash<std::uint32_t>{}(key.glyph));
    mix(std::hash<std::uint32_t>{}(std::bit_cast<std::uint32_t>(key.pixelSize)));
    return hash;
}

Expected<std::optional<PlacedGlyph>> GlyphAtlas::place(const render::FontRasterizer& rasterizer,
                                                       render::FontId font, render::GlyphId glyph,
                                                       float pixelSize) {
    const Key key{.font = font.value, .glyph = glyph.value, .pixelSize = pixelSize};
    if (const auto found = m_glyphs.find(key); found != m_glyphs.end()) {
        return found->second;
    }
    Expected<render::GlyphBitmap> bitmap = rasterizer.rasterize(font, glyph, pixelSize);
    if (!bitmap) {
        return std::unexpected{bitmap.error()};
    }
    PlacedGlyph placed{.left = bitmap->left,
                       .top = bitmap->top,
                       .width = bitmap->width,
                       .height = bitmap->height,
                       .colored = !bitmap->colors.empty()};
    if (placed.width > 0 && placed.height > 0) {
        const std::uint32_t texels = placed.width * (placed.colored ? 4U : 1U);
        const auto spot = allocate(texels, placed.height);
        if (!spot) {
            return std::optional<PlacedGlyph>{};
        }
        placed.atlasX = spot->first;
        placed.atlasY = spot->second;
        m_uploads.push_back(AtlasUpload{.x = placed.atlasX,
                                        .y = placed.atlasY,
                                        .width = texels,
                                        .height = placed.height,
                                        .coverage = placed.colored ? componentsOf(bitmap->colors)
                                                                   : std::move(bitmap->coverage)});
    }
    m_glyphs.emplace(key, placed);
    return placed;
}

std::optional<std::pair<std::uint32_t, std::uint32_t>> GlyphAtlas::allocate(std::uint32_t width,
                                                                            std::uint32_t height) {
    if (width > m_size || height > m_size) {
        return std::nullopt;
    }
    // A glyph taller than the current shelf, or past its end, starts the next shelf.
    if (m_shelfX + width > m_size || height > m_shelfHeight) {
        if (m_shelfX > 0) {
            m_shelfY += m_shelfHeight;
            m_shelfX = 0;
            m_shelfHeight = 0;
        }
        if (m_shelfY + height > m_size) {
            return std::nullopt;
        }
        m_shelfHeight = std::max(m_shelfHeight, height);
    }
    const std::pair<std::uint32_t, std::uint32_t> spot{m_shelfX, m_shelfY};
    m_shelfX += width;
    return spot;
}

void GlyphAtlas::clear() noexcept {
    m_glyphs.clear();
    m_uploads.clear();
    m_shelfX = 0;
    m_shelfY = 0;
    m_shelfHeight = 0;
}

std::vector<AtlasUpload> GlyphAtlas::takeUploads() {
    return std::exchange(m_uploads, {});
}

} // namespace coil::render_opengl::detail
