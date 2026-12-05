#pragma once

#include "glyph_cache.hpp"

#include <coil/foundation/error.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/image.hpp>

namespace coil::render_software::detail {

/// Where glyph bitmaps come from (SPEC-0033): the renderer's rasterizer, through its cache.
struct GlyphSource {
    const render::FontRasterizer* rasterizer = nullptr;
    GlyphCache* cache = nullptr;
};

/// Clears `target` to transparent and draws `frame` into it (SPEC-0021 rules 2-7, SPEC-0033
/// rules 3-5). `scale` maps DIPs to pixels. Glyph runs need `glyphs`; without one they fail with
/// Unavailable. On failure `target` is left as it was.
[[nodiscard]] Expected<void> rasterize(const render::DrawList& frame, float scale,
                                       render::Image& target, GlyphSource glyphs);

} // namespace coil::render_software::detail
