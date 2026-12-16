#include <coil/widgets/number_range.hpp>

#include <algorithm>
#include <cmath>

namespace coil::widgets {

bool NumberRange::isValid() const noexcept {
    return min <= max && std::isfinite(step) && step >= 0.0;
}

double NumberRange::fit(double value) const noexcept {
    value = std::clamp(value, min, max);
    if (step > 0.0 && std::isfinite(value)) {
        const double from = std::isfinite(min) ? min : 0.0;
        const double stepped = from + (std::round((value - from) / step) * step);
        // Past the last whole step, the maximum may be nearer than it.
        value =
            std::isfinite(max) && std::abs(max - value) < std::abs(stepped - value) ? max : stepped;
    }
    return std::clamp(value, min, max);
}

} // namespace coil::widgets
