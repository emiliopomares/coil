#pragma once

#include <limits>

namespace coil::widgets {

/// The numbers a widget accepts.
struct NumberRange {
    double min = -std::numeric_limits<double>::infinity();
    double max = std::numeric_limits<double>::infinity();
    /// Values are whole steps from `min`, or from 0 if there is no minimum; 0 accepts any. `max` is
    /// accepted too, whether it is a whole step or not.
    double step = 0.0;

    /// Whether min <= max, neither is NaN, and the step is finite and >= 0.
    [[nodiscard]] bool isValid() const noexcept;

    /// The accepted number nearest to `value`. Preconditions: isValid(); `value` is not NaN.
    [[nodiscard]] double fit(double value) const noexcept;

    friend bool operator==(const NumberRange&, const NumberRange&) = default;
};

} // namespace coil::widgets
