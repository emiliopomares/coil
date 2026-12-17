#pragma once

#include <coil/foundation/error.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/text.hpp>

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace coil::render_opengl::detail {

/// Where a glyph's bitmap sits in the atlas, and how it hangs from the pen.
struct PlacedGlyph {
    std::int32_t left = 0;   ///< From the pen to the bitmap's left column, in pixels.
    std::int32_t top = 0;    ///< From the baseline up to the bitmap's top row, in pixels.
    std::uint32_t width = 0; ///< 0 for a glyph with no pixels (for example a space).
    std::uint32_t height = 0;
    std::uint32_t atlasX = 0; ///< The bitmap's top-left texel.
    std::uint32_t atlasY = 0;
    bool colored = false; ///< It takes four texels per pixel: r, g, b and a, side by side.

    friend constexpr bool operator==(PlacedGlyph, PlacedGlyph) = default;
};

/// Coverage, or colours by component, to copy into the atlas texture: `width` x `height` values at
/// (x, y), row-major.
struct AtlasUpload {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> coverage;
};

/// A square single-channel atlas of glyph bitmaps, packed in shelves (rows of glyphs), texel for
/// pixel, or four in a row for a glyph with colours of its own: glyphs are drawn without filtering,
/// so they need no padding. CPU bookkeeping only; the renderer copies takeUploads() into its
/// texture before drawing.
class GlyphAtlas {
public:
    explicit GlyphAtlas(std::uint32_t size) noexcept
        : m_size{size} {}

    /// The glyph's place, rasterizing and packing it on first use. nullopt when it does not fit
    /// in the space left (clear() and try again). Fails with `rasterizer`'s error.
    [[nodiscard]] Expected<std::optional<PlacedGlyph>>
    place(const render::FontRasterizer& rasterizer, render::FontId font, render::GlyphId glyph,
          float pixelSize);

    /// Forgets every glyph and pending upload; the whole atlas is free again.
    void clear() noexcept;

    /// The coverage packed since the last call, oldest first.
    [[nodiscard]] std::vector<AtlasUpload> takeUploads();

    [[nodiscard]] std::uint32_t size() const noexcept { return m_size; }

    /// How many glyphs are placed.
    [[nodiscard]] std::size_t glyphCount() const noexcept { return m_glyphs.size(); }

private:
    struct Key {
        std::uint64_t font = 0;
        std::uint32_t glyph = 0;
        float pixelSize = 0.0F;

        friend bool operator==(const Key&, const Key&) = default;
    };

    struct KeyHash {
        [[nodiscard]] std::size_t operator()(const Key& key) const noexcept;
    };

    /// A free spot for a `width` x `height` bitmap, opening a new shelf if needed; nullopt if
    /// none.
    [[nodiscard]] std::optional<std::pair<std::uint32_t, std::uint32_t>>
    allocate(std::uint32_t width, std::uint32_t height);

    std::uint32_t m_size;
    std::uint32_t m_shelfY = 0;      ///< Top of the current shelf.
    std::uint32_t m_shelfHeight = 0; ///< Height of the current shelf (its tallest glyph).
    std::uint32_t m_shelfX = 0;      ///< Next free column in the current shelf.
    std::unordered_map<Key, PlacedGlyph, KeyHash> m_glyphs;
    std::vector<AtlasUpload> m_uploads;
};

} // namespace coil::render_opengl::detail
