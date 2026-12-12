#pragma once

#include "glyph_cache.hpp"

#include <coil/foundation/error.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/font_rasterizer.hpp>
#include <coil/render/image.hpp>

#include <cstdint>
#include <map>

namespace coil::render_software::detail {

/// Where glyph bitmaps come from (SPEC-0033): the renderer's rasterizer, through its cache.
struct GlyphSource {
    const render::FontRasterizer* rasterizer = nullptr;
    GlyphCache* cache = nullptr;
};

/// The renderer's GPU surfaces, as images, by SurfaceId value.
using SurfaceImages = std::map<std::uint64_t, render::Image>;

/// Clears `target` to transparent and draws `frame` into it (SPEC-0021 rules 2-7, SPEC-0033
/// rules 3-5). `scale` maps DIPs to pixels. Glyph runs need `glyphs`; without one they fail with
/// Unavailable. DrawSurface shows a surface of `surfaces`; an unknown one fails with NotFound. On
/// failure `target` is left as it was.
[[nodiscard]] Expected<void> rasterize(const render::DrawList& frame, float scale,
                                       render::Image& target, GlyphSource glyphs,
                                       const SurfaceImages& surfaces);

} // namespace coil::render_software::detail
