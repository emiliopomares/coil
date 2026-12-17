#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coil::widgets {

namespace detail {
/// What a dropdown and its popup share (defined in dropdown.cpp).
struct DropdownState;
} // namespace detail

/// How a dropdown and its list look.
struct DropdownStyle {
    TextStyle text;
    render::Color normal = render::Color::fromRgba8(0x2E, 0x2E, 0x36);
    render::Color hovered = render::Color::fromRgba8(0x3A, 0x3A, 0x44);
    /// While pressed or open.
    render::Color active = render::Color::fromRgba8(0x26, 0x26, 0x2E);
    render::Color border = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    float borderWidth = 1.0F;
    /// Drawn around the content bounds while focused.
    render::Color focusRing = render::Color::fromRgba8(0xF5, 0xF5, 0xF5);
    float focusRingWidth = 2.0F;
    float cornerRadius = 4.0F;
    /// Between the content bounds and the selected option's text (left) or the arrow (right).
    foundation::Insets padding{.left = 10.0F, .top = 5.0F, .right = 10.0F, .bottom = 5.0F};
    /// The downward arrow: its width, its colour and the room between it and the text.
    float arrowSize = 8.0F;
    float arrowGap = 10.0F;
    render::Color arrow = render::Color::fromRgba8(0xC8, 0xC8, 0xD0);
    /// The open list.
    render::Color listBackground = render::Color::fromRgba8(0x26, 0x26, 0x2E);
    render::Color listBorder = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    /// The row under the pointer or picked with the arrow keys.
    render::Color highlightedRow = render::Color::fromRgba8(0x3B, 0x82, 0xF6);
    /// The row of the selected option, when it is not highlighted.
    render::Color selectedRow = render::Color::fromRgba8(0x34, 0x34, 0x3E);
    /// Between a row's edges and its text.
    foundation::Insets rowPadding{.left = 10.0F, .top = 4.0F, .right = 10.0F, .bottom = 4.0F};
    /// Between the list's top and bottom edges and its rows.
    float listPadding = 4.0F;
    /// Between the dropdown and the list.
    float listGap = 2.0F;
    /// Under it; none by default.
    render::Shadow shadow;
};

class DropdownPopup;

/// A drop-down list: shows the selected option and a downward arrow; a click (primary press and
/// release inside it) or Activate opens the list of options, drawn by its DropdownPopup, which the
/// owner places on top of the other widgets (e.g. the last child of a stacking root that covers
/// the window). While open: the pointer highlights the row under it and a click on a row selects
/// it; a press outside the list closes it (and goes no further); while the dropdown is focused,
/// Navigate Up/Down moves the highlight, Activate selects the highlighted option and Cancel
/// closes the list. Selecting a different option calls onSelect. Focusable. Automation: role
/// Button, name = the selected option, focused state, action "press". UI thread only. Borrows
/// `shaper`, which must outlive the dropdown and its popup.
class Dropdown : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// A dropdown of `options`, `selected` selected. Fails as Label::create does for any option.
    /// Precondition: on the context's UI thread; `options` is not empty; `selected` <
    /// options.size(); the style's sizes are finite and >= 0.
    [[nodiscard]] static Expected<std::unique_ptr<Dropdown>>
    create(core::UiContext& context, const render::TextShaper& shaper, DropdownStyle style,
           std::vector<std::string> options, std::size_t selected = 0);

    /// For create() only (passkey).
    Dropdown(ConstructionKey key, core::UiContext& context,
             std::shared_ptr<detail::DropdownState> state);

    /// The popup that draws the open list, to place on top of the other widgets. Precondition:
    /// called once.
    [[nodiscard]] std::unique_ptr<DropdownPopup> takePopup();

    /// Called with the option's index when a different option is selected from the list, on the
    /// UI thread, inside the popup's or the dropdown's event handling: it must not destroy either
    /// of them or their ancestors (defer that). Replaces any earlier callback.
    void setOnSelect(std::function<void(std::size_t)> onSelect);

    /// Selects option `index` without calling onSelect, and invalidates. Precondition: `index` <
    /// options().size().
    void setSelected(std::size_t index);

    [[nodiscard]] std::size_t selected() const noexcept;

    [[nodiscard]] const std::vector<std::string>& options() const noexcept;

    [[nodiscard]] bool isOpen() const noexcept;

    /// The highlighted row while open.
    [[nodiscard]] std::optional<std::size_t> highlighted() const noexcept;

    /// Closes the list, if open, without selecting.
    void close();

    [[nodiscard]] bool isHovered() const noexcept { return m_hovered; }

    [[nodiscard]] bool isFocused() const noexcept { return m_focused; }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// The widest option's text, the arrow and the padding; one line high.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Remembers where the list opens from.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    /// A primary press or release: a click opens or closes the list.
    [[nodiscard]] core::Reply onPress(const core::Intent& intent);
    /// Activate, Navigate and Cancel.
    [[nodiscard]] core::Reply onKey(const core::Intent& intent);
    /// Opens the list with the selected option highlighted.
    void open();
    /// Sets `flag` to `value`, invalidating if it changed.
    void update(bool& flag, bool value);

    std::shared_ptr<detail::DropdownState> m_state;
    bool m_popupTaken = false;
    bool m_hovered = false;
    bool m_pressed = false;
    bool m_focused = false;
};

/// Draws a Dropdown's open list below the dropdown (above it if there is no room below), within
/// its own bounds, and takes every pointer intent in its bounds while the list is open. Closed, it
/// draws nothing and lets every point through. Place it over the widgets the list may cover, with
/// bounds covering them. Automation: role List, name = the selected option, enabled while open.
/// Shares its dropdown's options and selection (both stay valid if either is destroyed first).
/// UI thread only.
class DropdownPopup : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// For Dropdown::takePopup() only (passkey).
    DropdownPopup(ConstructionKey key, core::UiContext& context,
                  std::shared_ptr<detail::DropdownState> state);

    /// The open list's rectangle (from the dropdown's and this popup's last layout), or nullopt
    /// while closed.
    [[nodiscard]] std::optional<foundation::Rect> listBounds() const;

    /// Row `index`'s rectangle while open. Precondition: `index` < the number of options.
    [[nodiscard]] std::optional<foundation::Rect> rowBounds(std::size_t index) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// Never while closed; while open, every point in its bounds, so presses outside the list
    /// close it.
    [[nodiscard]] bool hitTest(foundation::Point position) const override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    friend class Dropdown;

    /// The row at `position` while open, if any.
    [[nodiscard]] std::optional<std::size_t> rowAt(foundation::Point position) const;

    std::shared_ptr<detail::DropdownState> m_state;
    /// A press outside the list closed it: its release is swallowed too.
    bool m_swallowRelease = false;
};

} // namespace coil::widgets
