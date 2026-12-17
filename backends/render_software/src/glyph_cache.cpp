#include "glyph_cache.hpp"

#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/text.hpp>

#include <cmath>
#include <cstddef>
#include <expected>
#include <utility>

namespace coil::render_software::detail {

namespace {

/// Bytes of coverage or colours a bitmap holds.
std::size_t sizeOf(const render::GlyphBitmap& bitmap) {
    return bitmap.coverage.size() + (bitmap.colors.size() * sizeof(Pixel));
}

} // namespace

Expected<const render::GlyphBitmap*> GlyphCache::lookup(const render::FontRasterizer& source,
                                                        render::FontId font, render::GlyphId glyph,
                                                        float pixelSize) {
    // A size that is not finite would break the map's ordering; let the rasterizer judge it.
    if (!std::isfinite(pixelSize)) {
        Expected<render::GlyphBitmap> bitmap = source.rasterize(font, glyph, pixelSize);
        if (!bitmap) {
            return std::unexpected(std::move(bitmap.error()));
        }
        return keepUncached(std::move(*bitmap));
    }
    const Key key{font.value, glyph.value, pixelSize};
    if (const auto found = m_index.find(key); found != m_index.end()) {
        m_entries.splice(m_entries.begin(), m_entries, found->second);
        return &found->second->bitmap;
    }
    Expected<render::GlyphBitmap> bitmap = source.rasterize(font, glyph, pixelSize);
    if (!bitmap) {
        return std::unexpected(std::move(bitmap.error()));
    }
    const std::size_t size = sizeOf(*bitmap);
    if (m_budget == 0 || size > m_budget) {
        return keepUncached(std::move(*bitmap));
    }
    while (m_bytes + size > m_budget) {
        const Entry& oldest = m_entries.back();
        m_bytes -= sizeOf(oldest.bitmap);
        m_index.erase(oldest.key);
        m_entries.pop_back();
    }
    m_entries.push_front(Entry{.key = key, .bitmap = std::move(*bitmap)});
    m_index.emplace(key, m_entries.begin());
    m_bytes += size;
    return &m_entries.front().bitmap;
}

const render::GlyphBitmap* GlyphCache::keepUncached(render::GlyphBitmap bitmap) {
    m_uncached = std::move(bitmap);
    return &m_uncached;
}

} // namespace coil::render_software::detail
