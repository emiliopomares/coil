#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>

#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace coil::widgets {

struct ScrollBarStyle {
    /// The bar's size across its axis.
    float thickness = 12.0F;
    /// Between the thumb and the bar's long edges.
    float thumbInset = 3.0F;
    /// The shortest the thumb gets, however long the content is.
    float minThumb = 24.0F;
    render::Color track = render::Color::fromRgba8(0x17, 0x17, 0x1C);
    render::Color thumb = render::Color::fromRgba8(0x3A, 0x3A, 0x48);
    render::Color hoveredThumb = render::Color::fromRgba8(0x5A, 0x5A, 0x6A);
};

/// Shows which part of some content is in view, and moves it: drag the thumb, or press beside it to
/// move by one view. It only reports the offset it wants; its owner decides and calls setRange.
/// Automation: role Slider, value = the offset. UI thread only.
class ScrollBar : public core::Widget {
public:
    ScrollBar(core::UiContext& context, layout::Axis axis, ScrollBarStyle style = {});

    /// The content's length, how much of it is in view, and where the view starts, in DIPs.
    void setRange(float content, float view, float offset);

    /// Called with the offset wanted (from 0 to content - view), on the UI thread.
    void setOnScroll(std::function<void(float)> onScroll);

    /// The thumb's rectangle (from the last layout); empty when all the content is in view.
    [[nodiscard]] foundation::Rect thumbBounds() const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// How far the view can go.
    [[nodiscard]] float range() const;
    [[nodiscard]] float thumbLength() const;
    /// `position` along the bar, from its start.
    [[nodiscard]] float along(foundation::Point position) const;
    [[nodiscard]] float trackLength() const;
    void request(float offset) const;

    layout::Axis m_axis;
    ScrollBarStyle m_style;
    float m_content = 0.0F;
    float m_view = 0.0F;
    float m_offset = 0.0F;
    std::function<void(float)> m_onScroll;
    /// While the thumb is dragged: where on the thumb it is held.
    std::optional<float> m_grip;
    bool m_hovered = false;
};

/// Which ways a scroll view moves.
enum class ScrollAxes : std::uint8_t { Vertical, Horizontal, Both };

struct ScrollViewStyle {
    ScrollAxes axes = ScrollAxes::Vertical;
    ScrollBarStyle bar;
    /// DIPs per wheel step.
    float step = 48.0F;
};

/// Shows a part of one child that may be larger than itself, and scrolls it with the wheel or with
/// scroll bars, which appear only when needed and take their space from the view. Along an axis
/// that scrolls the child is as long as it wants (at least the view); along the other it has the
/// view's size. A wheel step that cannot move the view goes on to the widgets around it. UI thread
/// only.
class ScrollView : public core::Widget {
public:
    explicit ScrollView(core::UiContext& context, ScrollViewStyle style = {});

    /// Puts `content` in the view, replacing any earlier content, and scrolls to the start.
    template <std::derived_from<core::Widget> W>
    W& setContent(std::unique_ptr<W> content) {
        W& added = *content;
        adopt(std::move(content));
        return added;
    }

    /// Scrolls so that the view starts at `offset` (DIPs) of the content, as far as that goes. The
    /// limits are those of the last layout; the next layout applies its own.
    void scrollTo(foundation::Point offset);

    /// Scrolls as little as needed to show `area`, given in root coordinates from the last layout.
    /// An area larger than the view shows its start.
    void reveal(foundation::Rect area);

    /// Where the view starts in the content.
    [[nodiscard]] foundation::Point offset() const noexcept { return m_offset; }

    /// The largest offset, from the last layout.
    [[nodiscard]] foundation::Point maxOffset() const noexcept { return m_maxOffset; }

    /// The part of the widget that shows the content (from the last layout).
    [[nodiscard]] foundation::Rect viewBounds() const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;

private:
    void adopt(std::unique_ptr<core::Widget> content);
    [[nodiscard]] bool scrolls(layout::Axis axis) const noexcept;
    /// The content's size in a view of `view`.
    [[nodiscard]] foundation::Size measureIn(foundation::Size view);
    [[nodiscard]] foundation::Point clamped(foundation::Point offset) const;

    ScrollViewStyle m_style;
    core::Widget* m_clip;       ///< Holds the content and cuts it to the view; a child.
    ScrollBar* m_verticalBar;   ///< A child.
    ScrollBar* m_horizontalBar; ///< A child.
    foundation::Point m_offset;
    foundation::Point m_maxOffset;
};

} // namespace coil::widgets
