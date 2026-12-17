#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace coil::widgets {

/// How a curve goes from one key to the next.
enum class CurveShape : std::uint8_t {
    Stepped,  ///< Stays at the key's value up to the next one.
    Straight, ///< In a line.
    Smooth,   ///< Along the keys' slopes.
};

/// A point that a curve goes through.
struct CurveKey {
    double x = 0.0;
    double y = 0.0;
    CurveShape shape = CurveShape::Smooth; ///< From here to the next key.
    /// For smooth stretches on either side. None: chosen so that the curve never passes a key's
    /// value before it gets there.
    std::optional<double> slope;

    friend bool operator==(const CurveKey&, const CurveKey&) = default;
};

/// A value for every x, given by keys: an animated property, a falloff, a tone curve. Before its
/// first key and after its last, it stays at their value. A plain value.
class Curve {
public:
    /// Without keys: 0 everywhere.
    Curve() = default;

    /// Of several keys at one x, the last counts. Precondition: every number is finite.
    explicit Curve(const std::vector<CurveKey>& keys);

    /// In ascending order of x, no two at the same.
    [[nodiscard]] const std::vector<CurveKey>& keys() const noexcept { return m_keys; }

    /// The curve's value at `x`, which is not NaN.
    [[nodiscard]] double at(double x) const;

    /// The slope that smooth stretches have at key `index`: its own, or the chosen one.
    /// Precondition: there is such a key.
    [[nodiscard]] double slopeAt(std::size_t index) const;

    /// Adds `key`, in place of one at the same x; its index. Precondition: its numbers are finite.
    std::size_t add(const CurveKey& key);

    /// Precondition: there is such a key.
    void remove(std::size_t index);

    /// Replaces key `index`. Preconditions: there is such a key, the numbers of `key` are finite,
    /// and its x is between those of the neighbours.
    void set(std::size_t index, const CurveKey& key);

    friend bool operator==(const Curve&, const Curve&) = default;

private:
    /// The slope of the line from key `index` to the next.
    [[nodiscard]] double rise(std::size_t index) const;

    std::vector<CurveKey> m_keys;
};

} // namespace coil::widgets
