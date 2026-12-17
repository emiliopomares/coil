#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <vector>

namespace coil::render {

/// What happens to a line that is wider than the room it has.
enum class TextFlow : std::uint8_t {
    Overflow, ///< It stays as it is, for the caller to clip.
    Ellipsis, ///< It is cut, and ends in "…".
    Wrap      ///< It goes on in the next line.
};

struct TextLayoutOptions {
    TextFlow flow = TextFlow::Overflow;
    float maxWidth = std::numeric_limits<float>::infinity(); ///< DIPs.
    /// The most lines, 0 for no limit. If there are more, the last one ends in "…".
    std::size_t maxLines = 0;
};

/// Text in lines from top to bottom, each as high as the font's line.
struct TextLayout {
    Size size;                       ///< The widest line by the height of all. DIPs.
    std::vector<MeasuredText> lines; ///< At least one; empty lines have no glyphs.
    /// Where each line starts in the text laid out, a byte offset; one per line. A line holds the
    /// text up to the next one's start, with the spaces it ends in and its line break, which it
    /// does not show.
    std::vector<std::size_t> starts;

    friend bool operator==(const TextLayout&, const TextLayout&) = default;
};

/// Breaks `utf8` into lines at its line breaks, and as `options` say. Wrapping breaks after spaces,
/// which then do not count, and after hyphens and slashes; a word wider than a whole line is broken
/// where it must be, after at least one character. Left-to-right text only. Fails as measureText
/// does. Precondition: `options.maxWidth` is not NaN.
[[nodiscard]] Expected<TextLayout> layoutText(const TextShaper& shaper, FontId font, float size,
                                              std::string_view utf8,
                                              const TextLayoutOptions& options = {});

/// Draws `text` with its top at `area`'s, and each line at `align` across its width: 0 is the left,
/// 0.5 the centre and 1 the right.
void drawText(Painter& painter, Rect area, const TextLayout& text, Color color, float align = 0.0F);

} // namespace coil::render
