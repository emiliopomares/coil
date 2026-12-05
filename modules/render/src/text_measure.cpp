#include <coil/foundation/error.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <expected>
#include <string_view>
#include <utility>

namespace coil::render {

Expected<MeasuredText> measureText(const TextShaper& shaper, FontId font, float size,
                                   std::string_view utf8) {
    // Shape first, so errors come in SPEC-0031 §4.3 order: font, then size, then text.
    Expected<ShapedRun> run = shaper.shape(font, size, utf8);
    if (!run) {
        return std::unexpected(std::move(run.error()));
    }
    const Expected<FontMetrics> metrics = shaper.metrics(font, size);
    if (!metrics) {
        return std::unexpected(metrics.error());
    }
    const float width = run->advance;
    return MeasuredText{
        .size = {.width = width, .height = metrics->ascent + metrics->descent + metrics->lineGap},
        .baseline = (metrics->lineGap / 2.0F) + metrics->ascent,
        .run = std::move(*run)};
}

} // namespace coil::render
