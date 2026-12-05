#include <coil/foundation/error.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <string_view>

namespace coil::render {

// Red-phase stub (SPEC-0034): an empty measurement.
Expected<MeasuredText> measureText(const TextShaper& /*shaper*/, FontId /*font*/, float /*size*/,
                                   std::string_view /*utf8*/) {
    return MeasuredText{};
}

} // namespace coil::render
