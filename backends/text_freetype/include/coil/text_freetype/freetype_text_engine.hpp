#pragma once

#include <coil/foundation/error.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string_view>

namespace coil::text_freetype {

class FreeTypeTextEngine;

/// Creates an engine with its own FreeType library instance. Fails with Unavailable if FreeType
/// cannot be initialized.
[[nodiscard]] Expected<std::unique_ptr<FreeTypeTextEngine>> createFreeTypeTextEngine();

/// Text shaping with HarfBuzz and glyph rasterization with FreeType (ADR-0018, SPEC-0032). One
/// object implements both text ports and they share one FontId space. Shaping is unhinted and
/// exactly linear in size; glyphs are rendered unhinted in 8-bit greyscale. Not thread-safe:
/// use each engine from one thread at a time.
class FreeTypeTextEngine final : public render::TextShaper, public render::FontRasterizer {
    struct Impl;

    /// Only createFreeTypeTextEngine can make one (passkey), so std::make_unique still works.
    struct Key {
        explicit Key() = default;
    };

public:
    /// For createFreeTypeTextEngine only (it alone can create a Key).
    FreeTypeTextEngine(Key key, std::unique_ptr<Impl> impl);
    ~FreeTypeTextEngine() override;
    FreeTypeTextEngine(const FreeTypeTextEngine&) = delete;
    FreeTypeTextEngine& operator=(const FreeTypeTextEngine&) = delete;
    FreeTypeTextEngine(FreeTypeTextEngine&&) = delete;
    FreeTypeTextEngine& operator=(FreeTypeTextEngine&&) = delete;

    /// Copies `data` and opens its face 0. InvalidArgument if FreeType or HarfBuzz cannot open it,
    /// or it has no glyphs.
    [[nodiscard]] Expected<render::FontId> loadFont(std::span<const std::byte> data) override;
    /// The font's horizontal extents (OS/2 typographic or hhea, as the font asks), scaled by
    /// size / unitsPerEm.
    [[nodiscard]] Expected<render::FontMetrics> metrics(render::FontId font,
                                                        float size) const override;
    /// Shapes with HarfBuzz, left to right, with its default features. A code point the font
    /// lacks gives glyph 0.
    [[nodiscard]] Expected<render::ShapedRun> shape(render::FontId font, float size,
                                                    std::string_view utf8) const override;
    /// Renders the glyph unhinted in 8-bit greyscale. NotFound for a glyph id at or past the
    /// font's glyph count; Internal if FreeType fails on a valid glyph.
    [[nodiscard]] Expected<render::GlyphBitmap>
    rasterize(render::FontId font, render::GlyphId glyph, float pixelSize) const override;

private:
    friend Expected<std::unique_ptr<FreeTypeTextEngine>> createFreeTypeTextEngine();

    std::unique_ptr<Impl> m_impl;
};

/// The bytes of the bundled default font, Inter Regular (SPEC-0032). Valid for the life of the
/// program.
[[nodiscard]] std::span<const std::byte> defaultFontData() noexcept;

/// The default font's copyright notice and licence (SIL Open Font License 1.1), as UTF-8, so
/// applications can show it. Every distribution that contains the font must carry this text.
/// Valid for the life of the program.
[[nodiscard]] std::string_view defaultFontLicense() noexcept;

} // namespace coil::text_freetype
