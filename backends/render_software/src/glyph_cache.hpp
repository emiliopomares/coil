#pragma once

#include <coil/foundation/error.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/text.hpp>

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <tuple>

namespace coil::render_software::detail {

/// Glyph bitmaps kept between frames (SPEC-0033 rule 6): keyed by (font, glyph, pixel size), at
/// most `budgetBytes` of coverage, the least recently used evicted first.
class GlyphCache {
public:
    explicit GlyphCache(std::size_t budgetBytes) noexcept
        : m_budget(budgetBytes) {}

    /// The bitmap of `glyph` at `pixelSize`: from the cache, or rasterized by `source` and then
    /// cached if it fits. Fails with `source`'s error. The pointer is valid until the next lookup.
    [[nodiscard]] Expected<const render::GlyphBitmap*> lookup(const render::FontRasterizer& source,
                                                              render::FontId font,
                                                              render::GlyphId glyph,
                                                              float pixelSize);

    /// Bytes of coverage currently cached.
    [[nodiscard]] std::size_t bytes() const noexcept { return m_bytes; }

private:
    using Key = std::tuple<std::uint64_t, std::uint32_t, float>;

    struct Entry {
        Key key;
        render::GlyphBitmap bitmap;
    };

    /// Keeps `bitmap` outside the cache, for one lookup (too large, or no budget).
    const render::GlyphBitmap* keepUncached(render::GlyphBitmap bitmap);

    std::size_t m_budget;
    std::size_t m_bytes = 0;
    std::list<Entry> m_entries; ///< Most recently used first.
    std::map<Key, std::list<Entry>::iterator> m_index;
    render::GlyphBitmap m_uncached;
};

} // namespace coil::render_software::detail
