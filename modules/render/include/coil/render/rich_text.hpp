#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <cstddef>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace coil::render {

/// A piece of text in a style of its own.
struct TextSpan {
    std::string text; ///< UTF-8.
    FontId font;
    float size = 14.0F; ///< DIPs.
    Color color;

    friend bool operator==(const TextSpan&, const TextSpan&) = default;
};

/// Text of one span on one line, shaped, `x` DIPs from the line's left. Its glyphs' clusters are
/// byte offsets into the span's text.
struct PlacedRun {
    ShapedRun run;
    float x = 0.0F;
    Color color;
    std::size_t span = 0; ///< The index of the span it shows.

    friend bool operator==(const PlacedRun&, const PlacedRun&) = default;
};

/// A line of text in several styles, every run on the same baseline.
struct RichLine {
    /// width = up to the end of its last run, without the spaces it ends in; height = from the
    /// highest ascent to the lowest descent of its runs, with their line gaps. DIPs.
    Size size;
    float baseline = 0.0F; ///< From the top of `size` down to the baseline. DIPs.
    std::vector<PlacedRun> runs;

    friend bool operator==(const RichLine&, const RichLine&) = default;
};

/// Text in several styles in lines from top to bottom.
struct RichTextLayout {
    Size size;                   ///< The widest line by the height of all. DIPs.
    std::vector<RichLine> lines; ///< At least one.

    friend bool operator==(const RichTextLayout&, const RichTextLayout&) = default;
};

/// Lays `spans` out one after another, in lines: a line ends at a line break, and where the next
/// word would go past `maxWidth` (DIPs). Words end after spaces, which do not count at the end of a
/// line, and after hyphens and slashes, as in layoutText; a word wider than a whole line stays
/// whole. Each span is shaped on its own, so no ligature or kerning crosses from one to the next.
/// Left-to-right text only. Fails as measureText does. Precondition: `maxWidth` is not NaN.
[[nodiscard]] Expected<RichTextLayout>
layoutRichText(const TextShaper& shaper, std::span<const TextSpan> spans,
               float maxWidth = std::numeric_limits<float>::infinity());

/// Draws `text` with its top at `area`'s, and each line at `align` across its width: 0 is the left,
/// 0.5 the centre and 1 the right.
void drawRichText(Painter& painter, Rect area, const RichTextLayout& text, float align = 0.0F);

} // namespace coil::render
