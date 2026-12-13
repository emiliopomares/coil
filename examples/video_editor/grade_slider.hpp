#pragma once

#include "theme.hpp"

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/painter.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace video_editor {

/// Which part of a grade a slider sets.
enum class GradeChannel : std::uint8_t { Hue, Saturation, Lightness };

/// "Hue", "Saturation" or "Lightness".
[[nodiscard]] std::string_view nameOf(GradeChannel channel) noexcept;

/// A slider for one channel of a colour grade, over a gradient track showing what it does: the
/// hue wheel unrolled from -180 to 180 degrees, grey to vivid, or black to white. Its name sits
/// above the track on the left and its value on the right ("+30°", "-25%").
///
/// A primary press anywhere on it moves the thumb there and drags it (pointer capture). When
/// focused, Navigate Left and Right step the value (1 degree or 1%) and Activate resets it to 0.
/// Every change made by the user calls onChanged. Automation: role Slider, name the channel's,
/// value the number.
class GradeSlider final : public coil::core::Widget {
public:
    /// Height of the whole slider, in DIPs.
    static constexpr float kHeight = 40.0F;
    /// Height of the gradient track and radius of the thumb, in DIPs.
    static constexpr float kTrackHeight = 10.0F;
    static constexpr float kThumbRadius = 8.0F;

    GradeSlider(coil::core::UiContext& context, const TextCache& text, GradeChannel channel);

    [[nodiscard]] GradeChannel channel() const noexcept { return m_channel; }

    /// The value: degrees in [-180, 180] for hue, else a fraction in [-1, 1].
    [[nodiscard]] float value() const noexcept { return m_value; }

    [[nodiscard]] float minimum() const noexcept;
    [[nodiscard]] float maximum() const noexcept;
    /// Sets the value, clamped into range (NaN counts as 0); invalidates on change. Does not call
    /// onChanged.
    void setValue(float value);
    void setOnChanged(std::function<void(float)> onChanged);

    /// "+30°", "-25%", "0°"...
    [[nodiscard]] std::string valueText() const;
    /// The track's rectangle from the last layout (root coordinates, DIPs).
    [[nodiscard]] coil::foundation::Rect trackBounds() const noexcept;
    /// The x of `value` on the track.
    [[nodiscard]] float xOf(float value) const noexcept;

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

protected:
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void paint(coil::render::Painter& painter) const override;
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override;

private:
    /// The value the user picked: rounded to a whole degree or percent, then set and reported.
    void choose(float value);
    [[nodiscard]] float valueAt(float x) const noexcept;
    [[nodiscard]] coil::render::Paint trackPaint() const;

    const TextCache* m_text;
    GradeChannel m_channel;
    float m_value = 0.0F;
    bool m_dragging = false;
    bool m_focused = false;
    std::function<void(float)> m_onChanged;
};

} // namespace video_editor
