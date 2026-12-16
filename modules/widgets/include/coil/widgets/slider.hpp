#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/number_range.hpp>

#include <functional>
#include <optional>

namespace coil::widgets {

struct SliderStyle {
    render::Color track = render::Color::fromRgba8(0x1B, 0x1B, 0x21);
    /// From the start to the value.
    render::Color fill = render::Color::fromRgba8(0x3B, 0x82, 0xF6);
    render::Color thumb = render::Color::fromRgba8(0xE8, 0xE8, 0xEC);
    render::Color disabled = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    render::Color focusRing = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    float trackHeight = 4.0F;
    float thumbRadius = 7.0F;
    /// How wide it is where nothing else decides.
    float width = 160.0F;
};

/// A number between two ends, dragged along a horizontal track: a press anywhere on it moves the
/// thumb there. While focused, Left and Right move it by a step (a hundredth of the range if any
/// number is accepted), and Home and End to the ends. Calls onChange as the value changes, and
/// onCommit once a drag or a key is done. Escape during a drag goes back. Automation: role Slider,
/// value = the number. UI thread only.
class Slider : public core::Widget {
public:
    /// Starts at the accepted number nearest to `value`. Preconditions: `range` is valid, with ends
    /// that are finite and differ.
    Slider(core::UiContext& context, NumberRange range, double value, SliderStyle style = {});

    [[nodiscard]] double value() const noexcept { return m_value; }

    /// Moves to the accepted number nearest to `value`, without calling back. Ignored during a
    /// drag. Precondition: `value` is not NaN.
    void setValue(double value);

    [[nodiscard]] const NumberRange& range() const noexcept { return m_range; }

    void setOnChange(std::function<void(double)> onChange);
    void setOnCommit(std::function<void(double)> onCommit);

    /// The centre of the thumb (from the last layout).
    [[nodiscard]] foundation::Point thumbCenter() const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// Disabling ends a drag, going back.
    void enabledChanged() override;
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// The x where the thumb's centre starts, and how far it goes.
    [[nodiscard]] float trackStart() const;
    [[nodiscard]] float trackLength() const;
    [[nodiscard]] double valueAt(float x) const;
    /// Moves for the user: calls onChange if the value is another one.
    void change(double value);
    /// Calls onCommit if the value is not `before`.
    void commit(double before) const;
    [[nodiscard]] bool cancelDrag();
    [[nodiscard]] core::Reply onKey(const core::Intent& intent);

    NumberRange m_range;
    SliderStyle m_style;
    double m_value;
    std::function<void(double)> m_onChange;
    std::function<void(double)> m_onCommit;
    std::optional<double> m_draggedFrom; ///< The value when the drag began.
    bool m_focused = false;
};

struct ProgressBarStyle {
    render::Color track = render::Color::fromRgba8(0x1B, 0x1B, 0x21);
    render::Color fill = render::Color::fromRgba8(0x3B, 0x82, 0xF6);
    float height = 6.0F;
    /// How wide it is where nothing else decides.
    float width = 160.0F;
};

/// How much of something is done. UI thread only.
class ProgressBar : public core::Widget {
public:
    explicit ProgressBar(core::UiContext& context, ProgressBarStyle style = {});

    /// Limited to 0..1. Precondition: not NaN.
    void setFraction(float fraction);

    [[nodiscard]] float fraction() const noexcept { return m_fraction; }

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    /// Role Group, value = the fraction.
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    ProgressBarStyle m_style;
    float m_fraction = 0.0F;
};

} // namespace coil::widgets
