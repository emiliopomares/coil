#pragma once

#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>

#include <string_view>

namespace coil::render {

/// A single line of text, measured for layout (SPEC-0034).
struct MeasuredText {
    /// width = the run's advance; height = ascent + descent + lineGap (the line height). DIPs.
    Size size;
    /// From the top of `size` down to the baseline: lineGap / 2 + ascent (half the gap above, half
    /// below, as CSS does). DIPs.
    float baseline = 0.0F;
    /// The shaped text, to draw with Painter::drawGlyphRun at (left, top + baseline).
    ShapedRun run;

    friend bool operator==(const MeasuredText&, const MeasuredText&) = default;
};

/// Shapes `utf8` with `font` at `size` DIPs and measures it as one line. Empty text keeps the
/// line height. Fails with the shaper's error: NotFound for an unknown font, InvalidArgument for
/// an invalid size or text.
[[nodiscard]] Expected<MeasuredText> measureText(const TextShaper& shaper, FontId font, float size,
                                                 std::string_view utf8);

} // namespace coil::render
