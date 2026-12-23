#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace coil::widgets {

/// How a splitter places its two panes.
enum class SplitAxis : std::uint8_t {
    /// Side by side: the first pane on the left, a vertical divider, the second on the right.
    Horizontal,
    /// Stacked: the first pane on top, a horizontal divider, the second below.
    Vertical
};

/// How a splitter's divider looks.
struct SplitterStyle {
    /// The divider's thickness across the split, in DIPs (>= 0).
    float thickness = 6.0F;
    /// How far beyond each side of the divider the pointer still grabs it, in DIPs (>= 0). Not
    /// drawn; the grab area overlaps the panes' edges and takes those points from them.
    float grabMargin = 4.0F;
    render::Color divider = render::Color::fromRgba8(0x2A, 0x2A, 0x31);
    render::Color hovered = render::Color::fromRgba8(0x3B, 0x82, 0xF6);
    render::Color dragging = render::Color::fromRgba8(0x25, 0x63, 0xEB);
};

/// The smallest size each pane may be given along the split axis, in DIPs.
struct PaneMinimums {
    float first = 0.0F;
    float second = 0.0F;
};

/// Two panes and a draggable divider between them (ADR-0020 slice 4). Fills the space it is given
/// and shares it along its axis: the first pane gets `fraction` of the space left after the
/// divider, rounded to whole DIPs and kept within the panes' minimums; the second gets the rest.
/// When the space is too small for both minimums, the first pane's minimum wins. Splitters nest:
/// either pane may be another splitter.
///
/// A primary pointer press in the grab area (the divider plus `grabMargin` on each side) starts a
/// drag (with pointer capture): moving the pointer moves the divider, within the minimums;
/// releasing ends the drag. The divider is drawn in `hovered` while the pointer is over the grab
/// area and in `dragging` during a drag. Automation: role Group,
/// value = fraction. UI thread only.
class Splitter : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// A splitter along `axis` with `first` and `second` as its panes, split in half.
    /// Preconditions: on the context's UI thread; both panes are non-null and belong to `context`;
    /// `style.thickness` and `style.grabMargin` are finite and >= 0.
    [[nodiscard]] static std::unique_ptr<Splitter> create(core::UiContext& context, SplitAxis axis,
                                                          std::unique_ptr<core::Widget> first,
                                                          std::unique_ptr<core::Widget> second,
                                                          SplitterStyle style = {});

    /// For create() only (passkey).
    Splitter(ConstructionKey key, core::UiContext& context, SplitAxis axis, SplitterStyle style);

    [[nodiscard]] SplitAxis axis() const noexcept { return m_axis; }

    /// The first pane's share of the space after the divider, in [0, 1], as last set or dragged.
    /// The panes' minimums may give it a different share at layout.
    [[nodiscard]] float fraction() const noexcept { return m_fraction; }

    /// Sets the first pane's share, clamped into [0, 1] (NaN counts as 0.5); invalidates if it
    /// changes.
    void setFraction(float fraction);

    [[nodiscard]] PaneMinimums minimums() const noexcept { return m_minimums; }

    /// Sets the panes' minimums (negative or NaN count as 0); invalidates.
    void setMinimums(PaneMinimums minimums);

    /// Called with the new fraction whenever a drag moves the divider. Not called by setFraction.
    /// Replaces any earlier callback; an empty function clears it.
    void setOnFractionChanged(std::function<void(float)> onChanged);

    /// Called when the user right-clicks on the divider grab area (root coordinates, DIPs).
    /// Replaces any earlier callback; an empty function clears it.
    void setOnContextMenu(std::function<void(foundation::Point)> onContextMenu);

    [[nodiscard]] core::Widget& first() const noexcept { return *m_first; }

    [[nodiscard]] core::Widget& second() const noexcept { return *m_second; }

    /// The divider's rectangle from the last layout (root coordinates, DIPs).
    [[nodiscard]] foundation::Rect dividerBounds() const noexcept { return m_divider; }

    /// Where the pointer grabs the divider, from the last layout: the divider widened by
    /// `grabMargin` on each side along the axis, within the splitter's content (root coordinates).
    [[nodiscard]] foundation::Rect grabBounds() const noexcept { return m_grab; }

    [[nodiscard]] bool isDividerHovered() const noexcept { return m_hovered; }

    [[nodiscard]] bool isDragging() const noexcept { return m_drag.has_value(); }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;
    /// A resize cursor across the split (ResizeHorizontal for side-by-side panes, ResizeVertical
    /// for stacked ones) over the grab area and during a drag; otherwise nullopt.
    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point position) const override;

protected:
    /// The whole space allowed (the panes' natural sizes on an unbounded axis).
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Places the first pane, the divider and the second pane along the axis.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;
    /// The grab area is taken ahead of the panes (SPEC-0040 rule 3a).
    [[nodiscard]] bool hitTestBeforeChildren(foundation::Point position) const override;

private:
    /// A drag in progress: where along the axis the pointer grabbed the divider, relative to the
    /// divider's start.
    struct Drag {
        float grabOffset;
    };

    /// The first pane's extent along the axis for `available` DIPs after the divider.
    [[nodiscard]] float firstExtent(float available) const noexcept;
    /// `point`'s coordinate along the axis.
    [[nodiscard]] float along(foundation::Point point) const noexcept;
    /// Moves the divider so that it starts `start` DIPs along the axis from the content's start.
    void dragTo(float start);
    /// Sets the fraction and reports it to the callback if it changed.
    void changeFraction(float fraction);
    /// Sets `flag` to `value`, invalidating if it changed.
    void update(bool& flag, bool value);

    SplitAxis m_axis;
    SplitterStyle m_style;
    core::Widget* m_first = nullptr;  ///< Owned as a child.
    core::Widget* m_second = nullptr; ///< Owned as a child.
    float m_fraction = 0.5F;
    PaneMinimums m_minimums;
    std::function<void(float)> m_onFractionChanged;
    std::function<void(foundation::Point)> m_onContextMenu;
    foundation::Rect m_divider;
    /// See grabBounds().
    foundation::Rect m_grab;
    /// The space after the divider at the last layout, along the axis.
    float m_available = 0.0F;
    std::optional<Drag> m_drag;
    bool m_hovered = false;
};

} // namespace coil::widgets
