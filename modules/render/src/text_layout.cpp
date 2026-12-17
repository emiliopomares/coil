#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::render {

namespace {

constexpr std::string_view kEllipsis = "\xE2\x80\xA6";
/// Widths that differ by less are the same: sums of advances are not exact.
constexpr float kSlack = 0.01F;

/// Where a line of text may be cut: a byte offset, and its x.
struct Stop {
    std::size_t byte = 0;
    float x = 0.0F;
};

/// The stops of `run`, which shows `text`, from its start to its end.
std::vector<Stop> stopsOf(const ShapedRun& run, std::string_view text) {
    std::vector<Stop> stops{Stop{}};
    for (const ShapedGlyph& glyph : run.glyphs) {
        if (glyph.cluster > stops.back().byte) {
            stops.push_back({.byte = glyph.cluster, .x = glyph.position.x});
        }
    }
    if (text.size() > stops.back().byte) {
        stops.push_back({.byte = text.size(), .x = run.advance});
    }
    return stops;
}

std::string_view withoutEndSpaces(std::string_view text) {
    const std::size_t last = text.find_last_not_of(' ');
    return text.substr(0, last == std::string_view::npos ? 0 : last + 1);
}

/// Lays out one text with one font.
class LineBreaker {
public:
    LineBreaker(const TextShaper& shaper, FontId font, float size, const TextLayoutOptions& options)
        : m_shaper{&shaper}
        , m_font{font}
        , m_size{size}
        , m_options{options} {}

    /// Adds the lines of `paragraph`, which has no line breaks and starts at byte `start` of the
    /// text. `last` if nothing follows it.
    [[nodiscard]] Expected<void> add(std::string_view paragraph, std::size_t start, bool last) {
        m_start = start;
        while (!isFull()) {
            const bool lastLine = m_layout.lines.size() + 1 == m_options.maxLines;
            Expected<MeasuredText> whole = measured(paragraph);
            if (!whole) {
                return std::unexpected{whole.error()};
            }
            const bool fits = whole->size.width <= m_options.maxWidth + kSlack;
            const bool wraps = !fits && m_options.flow == TextFlow::Wrap;
            const bool cut =
                (!fits && m_options.flow == TextFlow::Ellipsis) || (lastLine && (wraps || !last));
            if (cut) {
                return addCut(paragraph, *whole);
            }
            if (!wraps) {
                append(std::move(*whole));
                return {};
            }
            const std::size_t end = lineEnd(paragraph, stopsOf(whole->run, paragraph));
            Expected<MeasuredText> line = measured(withoutEndSpaces(paragraph.substr(0, end)));
            if (!line) {
                return std::unexpected{line.error()};
            }
            append(std::move(*line));
            paragraph.remove_prefix(end);
            m_start += end;
            if (paragraph.empty()) {
                break; // Only spaces were left.
            }
        }
        return {};
    }

    [[nodiscard]] bool isFull() const {
        return m_options.maxLines > 0 && m_layout.lines.size() >= m_options.maxLines;
    }

    [[nodiscard]] TextLayout take() { return std::move(m_layout); }

private:
    [[nodiscard]] Expected<MeasuredText> measured(std::string_view text) const {
        return measureText(*m_shaper, m_font, m_size, text);
    }

    void append(MeasuredText line) {
        m_layout.size.width = std::max(m_layout.size.width, line.size.width);
        m_layout.size.height += line.size.height;
        m_layout.lines.push_back(std::move(line));
        m_layout.starts.push_back(m_start);
    }

    /// Adds as much of `paragraph` as fits with an ellipsis after it.
    [[nodiscard]] Expected<void> addCut(std::string_view paragraph, const MeasuredText& whole) {
        const Expected<MeasuredText> ellipsis = measured(kEllipsis);
        if (!ellipsis) {
            return std::unexpected{ellipsis.error()};
        }
        const float room = m_options.maxWidth - ellipsis->size.width + kSlack;
        std::size_t end = 0;
        for (const Stop& stop : stopsOf(whole.run, paragraph)) {
            if (stop.x <= room) {
                end = stop.byte;
            }
        }
        std::string text{withoutEndSpaces(paragraph.substr(0, end))};
        text += kEllipsis;
        Expected<MeasuredText> line = measured(text);
        if (!line) {
            return std::unexpected{line.error()};
        }
        append(std::move(*line));
        return {};
    }

    /// Where the first line of `text`, which is too wide, ends: past the spaces it ends in.
    [[nodiscard]] std::size_t lineEnd(std::string_view text, const std::vector<Stop>& stops) const {
        // The first stop that is too far; the text's end is, so there is one.
        auto over = std::ranges::find_if(
            stops, [this](const Stop& stop) { return stop.x > m_options.maxWidth + kSlack; });
        // Spaces at the end of a line may stick out.
        while (over != stops.end() && text.at(std::prev(over)->byte) == ' ') {
            ++over;
        }
        if (over == stops.end()) {
            return text.size();
        }
        const std::size_t furthest = std::prev(over)->byte;
        const std::size_t space =
            furthest > 0 ? text.find_last_of(" -/", furthest - 1) : std::string_view::npos;
        // Spaces at its very start do not make a line.
        if (space != std::string_view::npos && text.find_first_not_of(' ') <= space) {
            return space + 1;
        }
        return furthest > 0 ? furthest : stops.at(1).byte;
    }

    const TextShaper* m_shaper;
    FontId m_font;
    float m_size;
    TextLayoutOptions m_options;
    TextLayout m_layout;
    std::size_t m_start = 0; ///< Where the next line starts in the text.
};

} // namespace

Expected<TextLayout> layoutText(const TextShaper& shaper, FontId font, float size,
                                std::string_view utf8, const TextLayoutOptions& options) {
    COIL_EXPECTS(!std::isnan(options.maxWidth));
    LineBreaker breaker{shaper, font, size, options};
    std::size_t start = 0;
    while (true) {
        const std::size_t end = utf8.find('\n', start);
        const bool last = end == std::string_view::npos;
        const std::string_view paragraph =
            utf8.substr(start, last ? std::string_view::npos : end - start);
        if (const Expected<void> added = breaker.add(paragraph, start, last); !added) {
            return std::unexpected{added.error()};
        }
        if (last || breaker.isFull()) {
            return breaker.take();
        }
        start = end + 1;
    }
}

void drawText(Painter& painter, Rect area, const TextLayout& text, Color color, float align) {
    float top = area.top();
    for (const MeasuredText& line : text.lines) {
        const float left = area.left() + ((area.size.width - line.size.width) * align);
        painter.drawGlyphRun(Point{.x = left, .y = top + line.baseline}, line.run, color);
        top += line.size.height;
    }
}

} // namespace coil::render
