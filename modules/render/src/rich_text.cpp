#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/rich_text.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::render {

namespace {

/// Widths that differ by less are the same: sums of advances are not exact.
constexpr float kSlack = 0.01F;

/// A word, or the part of one in a span: what lines are made of.
struct Piece {
    std::size_t span = 0;
    std::size_t offset = 0; ///< Where it starts in its span's text.
    MeasuredText shown;
    float trimmedWidth = 0.0F; ///< Without the spaces it ends in.
    bool breaksAfter = false;  ///< A line may end after it.
    bool endsLine = false;     ///< A line break follows it.
};

/// The text of a piece, before it is measured.
struct Cut {
    std::string_view text;
    std::size_t offset = 0;
    bool breaksAfter = false;
    bool endsLine = false;
};

/// `text` cut after runs of spaces, hyphens and slashes, and at line breaks, which go.
std::vector<Cut> cutWords(std::string_view text) {
    std::vector<Cut> cuts;
    std::size_t from = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        const char byte = text.at(at);
        if (byte == '\n') {
            cuts.push_back({.text = text.substr(from, at - from),
                            .offset = from,
                            .breaksAfter = true,
                            .endsLine = true});
            from = at + 1;
            continue;
        }
        const bool spacesEnd = byte == ' ' && (at + 1 == text.size() || text.at(at + 1) != ' ');
        if (spacesEnd || byte == '-' || byte == '/') {
            cuts.push_back(
                {.text = text.substr(from, at + 1 - from), .offset = from, .breaksAfter = true});
            from = at + 1;
        }
    }
    if (from < text.size()) {
        cuts.push_back(
            {.text = text.substr(from), .offset = from}); // It may go on in the next span.
    }
    return cuts;
}

/// The pieces of `spans`, measured.
Expected<std::vector<Piece>> piecesOf(const TextShaper& shaper, std::span<const TextSpan> spans) {
    std::vector<Piece> pieces;
    for (std::size_t index = 0; index < spans.size(); ++index) {
        const TextSpan& span = *std::next(spans.begin(), static_cast<std::ptrdiff_t>(index));
        for (const Cut& cut : cutWords(span.text)) {
            Expected<MeasuredText> shown = measureText(shaper, span.font, span.size, cut.text);
            if (!shown) {
                return std::unexpected{shown.error()};
            }
            float trimmed = shown->size.width;
            if (cut.text.ends_with(' ')) {
                const std::size_t last = cut.text.find_last_not_of(' ');
                const Expected<MeasuredText> word =
                    measureText(shaper, span.font, span.size,
                                cut.text.substr(0, last == std::string_view::npos ? 0 : last + 1));
                if (!word) {
                    return std::unexpected{word.error()};
                }
                trimmed = word->size.width;
            }
            pieces.push_back({.span = index,
                              .offset = cut.offset,
                              .shown = std::move(*shown),
                              .trimmedWidth = trimmed,
                              .breaksAfter = cut.breaksAfter,
                              .endsLine = cut.endsLine});
        }
    }
    return pieces;
}

/// Puts pieces on lines, one after another.
class LineBuilder {
public:
    LineBuilder(std::span<const TextSpan> spans, float maxWidth)
        : m_spans{spans}
        , m_maxWidth{maxWidth} {}

    /// Places the pieces of `word` on this line, or on the next if it does not fit.
    void addWord(std::span<const Piece> word) {
        float width = 0.0F;
        for (const Piece& piece : word) {
            width += piece.shown.size.width;
        }
        const float trimmed = width - word.back().shown.size.width + word.back().trimmedWidth;
        if (m_pieces > 0 && m_x + trimmed > m_maxWidth + kSlack) {
            endLine();
        }
        for (const Piece& piece : word) {
            place(piece);
        }
        if (word.back().endsLine) {
            endLine();
        }
    }

    /// The lines; the last one ends here, unless it has nothing and others came before.
    [[nodiscard]] RichTextLayout take(bool endsInLineBreak) {
        if (m_pieces > 0 || endsInLineBreak || m_layout.lines.empty()) {
            endLine();
        }
        return std::move(m_layout);
    }

private:
    void place(const Piece& piece) {
        if (!piece.shown.run.glyphs.empty()) {
            addRun(piece);
        }
        m_ascent = std::max(m_ascent, piece.shown.baseline);
        m_below = std::max(m_below, piece.shown.size.height - piece.shown.baseline);
        m_lastAscent = piece.shown.baseline;
        m_lastBelow = piece.shown.size.height - piece.shown.baseline;
        m_trimmed = m_x + piece.trimmedWidth;
        m_x += piece.shown.size.width;
        ++m_pieces;
    }

    /// Adds the glyphs of `piece` to the line: to its last run if that is of the same span.
    void addRun(const Piece& piece) {
        if (m_line.runs.empty() || m_line.runs.back().span != piece.span) {
            m_line.runs.push_back(
                {.run = {.font = piece.shown.run.font, .size = piece.shown.run.size},
                 .x = m_x,
                 .color =
                     std::next(m_spans.begin(), static_cast<std::ptrdiff_t>(piece.span))->color,
                 .span = piece.span});
        }
        PlacedRun& placed = m_line.runs.back();
        const float shift = m_x - placed.x;
        for (ShapedGlyph glyph : piece.shown.run.glyphs) {
            glyph.position.x += shift;
            glyph.cluster += static_cast<std::uint32_t>(piece.offset);
            placed.run.glyphs.push_back(glyph);
        }
        placed.run.advance = shift + piece.shown.run.advance;
    }

    void endLine() {
        if (m_pieces == 0) { // An empty line is as high as the text before it.
            m_ascent = m_lastAscent;
            m_below = m_lastBelow;
        }
        m_line.size = Size{.width = m_trimmed, .height = m_ascent + m_below};
        m_line.baseline = m_ascent;
        m_layout.size.width = std::max(m_layout.size.width, m_line.size.width);
        m_layout.size.height += m_line.size.height;
        m_layout.lines.push_back(std::exchange(m_line, {}));
        m_x = 0.0F;
        m_trimmed = 0.0F;
        m_ascent = 0.0F;
        m_below = 0.0F;
        m_pieces = 0;
    }

    std::span<const TextSpan> m_spans;
    float m_maxWidth;
    RichTextLayout m_layout;
    RichLine m_line;
    float m_x = 0.0F;
    float m_trimmed = 0.0F;
    float m_ascent = 0.0F;
    float m_below = 0.0F;
    float m_lastAscent = 0.0F;
    float m_lastBelow = 0.0F;
    std::size_t m_pieces = 0; ///< On this line.
};

} // namespace

Expected<RichTextLayout> layoutRichText(const TextShaper& shaper, std::span<const TextSpan> spans,
                                        float maxWidth) {
    COIL_EXPECTS(!std::isnan(maxWidth));
    const Expected<std::vector<Piece>> pieces = piecesOf(shaper, spans);
    if (!pieces) {
        return std::unexpected{pieces.error()};
    }
    LineBuilder builder{spans, maxWidth};
    const std::span<const Piece> all{*pieces};
    std::size_t first = 0;
    for (std::size_t at = 0; at < all.size(); ++at) {
        const Piece& piece = *std::next(all.begin(), static_cast<std::ptrdiff_t>(at));
        if (piece.breaksAfter || at + 1 == all.size()) {
            builder.addWord(all.subspan(first, at + 1 - first));
            first = at + 1;
        }
    }
    return builder.take(!all.empty() && all.back().endsLine);
}

void drawRichText(Painter& painter, Rect area, const RichTextLayout& text, float align) {
    float top = area.top();
    for (const RichLine& line : text.lines) {
        const float left = area.left() + ((area.size.width - line.size.width) * align);
        for (const PlacedRun& placed : line.runs) {
            painter.drawGlyphRun(Point{.x = left + placed.x, .y = top + line.baseline}, placed.run,
                                 placed.color);
        }
        top += line.size.height;
    }
}

} // namespace coil::render
