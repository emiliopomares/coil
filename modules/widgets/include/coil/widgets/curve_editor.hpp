#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/curve.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/number_range.hpp>
#include <coil/widgets/text_cache.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <utility>
#include <variant>

namespace coil::widgets {

/// What part of a curve shows.
struct CurveView {
    double left = 0.0;
    double right = 1.0;
    double bottom = 0.0;
    double top = 1.0;

    friend constexpr bool operator==(const CurveView&, const CurveView&) = default;
};

struct CurveEditorStyle {
    TextStyle text; ///< Of the numbers on the grid.
    render::Color background = render::Color::fromRgba8(0x1B, 0x1B, 0x21);
    render::Color grid = render::Color::fromRgba8(0x2E, 0x2E, 0x36);
    render::Color line = render::Color::fromRgba8(0xE8, 0xE8, 0xEC);
    render::Color key = render::Color::fromRgba8(0xE8, 0xE8, 0xEC);
    render::Color selected =
        render::Color::fromRgba8(0xF2, 0xC2, 0x30); ///< The key and its handles.
    render::Color disabled = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    render::Color focusRing = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    float lineWidth = 2.0F;
    float keyRadius = 4.5F;
    float handleLength = 40.0F; ///< From a key to the ends of its slope.
    float cornerRadius = 4.0F;
    float padding = 6.0F;  ///< Around the part of the curve in view.
    bool showsGrid = true; ///< And its numbers.
    /// The size where nothing else decides.
    foundation::Size size{.width = 240.0F, .height = 140.0F};
};

/// Shows a curve and lets the user change it. A press on the line adds a key there; keys are
/// dragged, not past their neighbours nor out of the ranges. The selected key has handles for the
/// slope of the smooth stretches beside it. While focused, the arrows move the selected key, and
/// Delete removes it unless it is the last one. Escape during a drag goes back.
///
/// The wheel zooms around the pointer and a middle or secondary drag moves the view, unless that is
/// turned off. Calls onChange as the curve changes, and onCommit once a drag or a key is done.
/// Automation: role Group, value = the number of keys. UI thread only. Borrows the shaper, which
/// must outlive it.
class CurveEditor final : public core::Widget {
public:
    /// Starts with the whole curve in view (frameAll).
    CurveEditor(core::UiContext& context, const render::TextShaper& shaper, Curve curve,
                CurveEditorStyle style);

    [[nodiscard]] const Curve& curve() const noexcept { return m_curve; }

    /// Does not call back. The selected key stays selected, unless there are fewer keys now.
    /// Ignored during a drag.
    void setCurve(Curve curve);

    /// Where the user can put keys; initially anywhere. Keys that are elsewhere stay there until
    /// they are moved. Precondition: both ranges are valid.
    void setRanges(NumberRange x, NumberRange y);

    [[nodiscard]] const CurveView& view() const noexcept { return m_view; }

    /// Precondition: left < right and bottom < top, all finite.
    void setView(CurveView view);

    /// Shows every key, with some room around them.
    void frameAll();

    /// Whether the user may zoom and move the view. Initially true.
    void setViewLocked(bool locked) noexcept { m_isLocked = locked; }

    [[nodiscard]] std::optional<std::size_t> selected() const noexcept { return m_selected; }

    /// Does not call back. Precondition: there is such a key.
    void select(std::optional<std::size_t> key);

    void setOnChange(std::function<void(const Curve&)> onChange) {
        m_onChange = std::move(onChange);
    }

    void setOnCommit(std::function<void(const Curve&)> onCommit) {
        m_onCommit = std::move(onCommit);
    }

    /// Called when the user selects another key or none.
    void setOnSelect(std::function<void(std::optional<std::size_t>)> onSelect) {
        m_onSelect = std::move(onSelect);
    }

    /// Where `x`, `y` is in the window (DIPs) and back, from the last layout.
    [[nodiscard]] foundation::Point toWindow(double x, double y) const noexcept;
    [[nodiscard]] double xAt(float window) const noexcept;
    [[nodiscard]] double yAt(float window) const noexcept;

    /// The end of the selected key's handle on one side, if it has one there.
    [[nodiscard]] std::optional<foundation::Point> handle(bool right) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point position) const override;

protected:
    /// Disabling ends a drag, going back.
    void enabledChanged() override;
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    struct DragKey {
        Curve before;
        /// From the pointer to the key (window DIPs).
        foundation::Point grab;
    };

    struct DragHandle {
        Curve before;
        bool isRight = false;
    };

    struct Pan {
        platform::PointerButton button = platform::PointerButton::Middle;
        foundation::Point last;
    };

    /// The part of the widget that shows the view.
    [[nodiscard]] foundation::Rect area() const noexcept;
    [[nodiscard]] std::optional<std::size_t> keyAt(foundation::Point window) const;
    [[nodiscard]] std::optional<bool> handleAt(foundation::Point window) const;
    [[nodiscard]] bool isOnLine(foundation::Point window) const;
    /// `key` within the ranges and, as key `index`, between its neighbours; none if there is no
    /// room for it.
    [[nodiscard]] std::optional<CurveKey> placed(std::size_t index, CurveKey key) const;

    /// For the user: these tell.
    void choose(std::optional<std::size_t> key);
    void change(Curve curve);
    void commit(const Curve& before) const;
    [[nodiscard]] bool cancelDrag();
    void removeSelected();
    void moveSelected(double x, double y);

    [[nodiscard]] core::Reply onDown(const core::PointerDown& down);
    [[nodiscard]] core::Reply onPress(foundation::Point at);
    void onMove(foundation::Point at);
    void onRelease();
    void onScroll(const core::Scroll& scroll);
    [[nodiscard]] core::Reply onKey(const core::Intent& intent);

    void paintGrid(render::Painter& painter) const;
    void paintLine(render::Painter& painter) const;
    void paintKeys(render::Painter& painter) const;

    CurveEditorStyle m_style;
    TextCache m_texts;
    Curve m_curve;
    NumberRange m_xRange;
    NumberRange m_yRange;
    CurveView m_view;
    std::optional<std::size_t> m_selected;
    std::variant<std::monostate, DragKey, DragHandle, Pan> m_gesture;
    std::function<void(const Curve&)> m_onChange;
    std::function<void(const Curve&)> m_onCommit;
    std::function<void(std::optional<std::size_t>)> m_onSelect;
    bool m_isLocked = false;
    bool m_focused = false;
};

} // namespace coil::widgets
