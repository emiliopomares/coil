#include <coil/foundation/assert.hpp>
#include <coil/widgets/curve.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <vector>

namespace coil::widgets {

namespace {

[[nodiscard]] bool isFinite(const CurveKey& key) noexcept {
    return std::isfinite(key.x) && std::isfinite(key.y) && std::isfinite(key.slope.value_or(0.0));
}

} // namespace

Curve::Curve(const std::vector<CurveKey>& keys) {
    m_keys.reserve(keys.size());
    for (const CurveKey& key : keys) {
        add(key);
    }
}

std::size_t Curve::add(const CurveKey& key) {
    COIL_EXPECTS(isFinite(key));
    const auto place = std::ranges::lower_bound(m_keys, key.x, {}, &CurveKey::x);
    const auto index = static_cast<std::size_t>(std::distance(m_keys.begin(), place));
    if (place != m_keys.end() && place->x == key.x) {
        *place = key;
    } else {
        m_keys.insert(place, key);
    }
    return index;
}

void Curve::remove(std::size_t index) {
    COIL_EXPECTS(index < m_keys.size());
    m_keys.erase(std::next(m_keys.begin(), static_cast<std::ptrdiff_t>(index)));
}

void Curve::set(std::size_t index, const CurveKey& key) {
    COIL_EXPECTS(index < m_keys.size() && isFinite(key));
    COIL_EXPECTS(index == 0 || m_keys.at(index - 1).x < key.x);
    COIL_EXPECTS(index + 1 == m_keys.size() || key.x < m_keys.at(index + 1).x);
    m_keys.at(index) = key;
}

double Curve::rise(std::size_t index) const {
    const CurveKey& from = m_keys.at(index);
    const CurveKey& to = m_keys.at(index + 1);
    return (to.y - from.y) / (to.x - from.x);
}

double Curve::slopeAt(std::size_t index) const {
    COIL_EXPECTS(index < m_keys.size());
    if (const CurveKey& key = m_keys.at(index); key.slope) {
        return *key.slope;
    }
    if (m_keys.size() == 1) {
        return 0.0;
    }
    if (index == 0) {
        return rise(0);
    }
    const double before = rise(index - 1);
    if (index + 1 == m_keys.size()) {
        return before;
    }
    const double after = rise(index);
    if (before * after <= 0.0) {
        return 0.0; // A peak, a valley or a level stretch: passing it would overshoot.
    }
    // The weighted harmonic mean of Fritsch and Butland, which keeps the curve monotone.
    const double left = m_keys.at(index).x - m_keys.at(index - 1).x;
    const double right = m_keys.at(index + 1).x - m_keys.at(index).x;
    const double leftShare = left + (2.0 * right);
    const double rightShare = (2.0 * left) + right;
    return (leftShare + rightShare) / ((leftShare / before) + (rightShare / after));
}

double Curve::at(double x) const {
    if (m_keys.empty()) {
        return 0.0;
    }
    if (x <= m_keys.front().x) {
        return m_keys.front().y;
    }
    const auto next = std::ranges::upper_bound(m_keys, x, {}, &CurveKey::x);
    if (next == m_keys.end()) {
        return m_keys.back().y;
    }
    const CurveKey& from = *std::prev(next);
    const double length = next->x - from.x;
    const double along = (x - from.x) / length;
    switch (from.shape) {
    case CurveShape::Stepped:
        return from.y;
    case CurveShape::Straight:
        return std::lerp(from.y, next->y, along);
    case CurveShape::Smooth:
        break;
    }
    // A cubic with the keys' values and slopes at its ends (Hermite).
    const auto index = static_cast<std::size_t>(std::distance(m_keys.begin(), next)) - 1;
    const double squared = along * along;
    const double cubed = squared * along;
    return (((2.0 * cubed) - (3.0 * squared) + 1.0) * from.y) +
           ((cubed - (2.0 * squared) + along) * length * slopeAt(index)) +
           (((3.0 * squared) - (2.0 * cubed)) * next->y) +
           ((cubed - squared) * length * slopeAt(index + 1));
}

} // namespace coil::widgets
