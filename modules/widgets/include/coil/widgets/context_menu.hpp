#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coil::widgets {

/// One entry of a context menu.
struct MenuItem {
    std::string label;
    /// Called when the item is chosen, after the menu has closed, on the UI thread inside the
    /// menu's event handling: it must not destroy the menu or its ancestors (defer that). May be
    /// empty.
    std::function<void()> onChoose;
    /// A disabled item is drawn dimmed and cannot be highlighted or chosen.
    bool enabled = true;
    /// Draws a thin line above the item, to group the items.
    bool separatorAbove = false;
};

/// How a context menu looks.
struct ContextMenuStyle {
    TextStyle text;
    render::Color background = render::Color::fromRgba8(0x26, 0x26, 0x2E);
    render::Color border = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    float borderWidth = 1.0F;
    float cornerRadius = 4.0F;
    /// The item under the pointer or picked with the arrow keys.
    render::Color highlightedRow = render::Color::fromRgba8(0x3B, 0x82, 0xF6);
    /// The text of a disabled item.
    render::Color disabledText = render::Color::fromRgba8(0x6A, 0x6A, 0x7A);
    render::Color separator = render::Color::fromRgba8(0x3A, 0x3A, 0x48);
    /// The room a separator takes; its line is one DIP high, in the middle.
    float separatorHeight = 9.0F;
    /// Between a row's edges and its text.
    foundation::Insets rowPadding{.left = 12.0F, .top = 5.0F, .right = 24.0F, .bottom = 5.0F};
    /// Between the menu's top and bottom edges and its rows.
    float menuPadding = 4.0F;
    /// The narrowest the menu gets.
    float minWidth = 140.0F;
};

/// A popup list of actions opened at a point, e.g. where an OpenContextMenu intent landed. Place
/// it over the widgets it may cover (e.g. the last child of a stacking root that covers the
/// window). Closed, it draws nothing and lets every point through. open() shows the items with
/// their top-left corner at the point, moved left and up as needed to stay inside its bounds.
/// While open it takes every pointer intent in its bounds: the pointer highlights the enabled item
/// under it, a release on an enabled item closes the menu and calls the item's onChoose, and a
/// press outside the menu closes it (and goes no further). While open it is focusable; when
/// focused, Navigate Up/Down moves the highlight over the enabled items, Activate chooses the
/// highlighted one and Cancel closes the menu. Automation: role Menu, name = the highlighted
/// item's label, enabled while open. UI thread only. Borrows `shaper`, which must outlive the
/// menu.
class ContextMenu : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Precondition: on the context's UI thread; the style's sizes are finite and >= 0.
    [[nodiscard]] static std::unique_ptr<ContextMenu>
    create(core::UiContext& context, const render::TextShaper& shaper, ContextMenuStyle style);

    /// For create() only (passkey).
    ContextMenu(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
                ContextMenuStyle style);

    /// Opens the menu at `at` (DIPs) with `items`, replacing any open menu, with nothing
    /// highlighted. Fails, leaving the menu as it was, if a label cannot be measured.
    /// Precondition: `items` is not empty.
    [[nodiscard]] Expected<void> open(foundation::Point at, std::vector<MenuItem> items);

    /// Closes the menu, if open, without choosing.
    void close();

    [[nodiscard]] bool isOpen() const noexcept { return m_open; }

    /// The items of the open (or last opened) menu.
    [[nodiscard]] std::size_t itemCount() const noexcept { return m_items.size(); }

    [[nodiscard]] const MenuItem& item(std::size_t index) const;

    [[nodiscard]] std::optional<std::size_t> highlighted() const noexcept { return m_highlighted; }

    /// The menu's rectangle (from the last layout), or nullopt while closed.
    [[nodiscard]] std::optional<foundation::Rect> menuBounds() const;

    /// Item `index`'s row while open. Precondition: `index` < itemCount().
    [[nodiscard]] std::optional<foundation::Rect> itemBounds(std::size_t index) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// Never while closed; while open, every point in its bounds, so presses outside the menu
    /// close it.
    [[nodiscard]] bool hitTest(foundation::Point position) const override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    [[nodiscard]] float rowHeight() const noexcept;
    /// The height of item `index`'s separator, or 0.
    [[nodiscard]] float separatorRoom(std::size_t index) const;
    [[nodiscard]] std::optional<std::size_t> itemAt(foundation::Point position) const;
    [[nodiscard]] core::Reply onPointer(const core::Intent& intent);
    [[nodiscard]] core::Reply onKey(const core::Intent& intent);
    /// Moves the highlight to the next (or previous) enabled item.
    void step(bool forward);
    void setHighlighted(std::optional<std::size_t> index);
    /// Closes the menu and calls item `index`'s onChoose.
    void choose(std::size_t index);

    const render::TextShaper* m_shaper;
    ContextMenuStyle m_style;
    std::vector<MenuItem> m_items;
    std::vector<render::MeasuredText> m_measured;
    foundation::Point m_at;
    std::optional<std::size_t> m_highlighted;
    bool m_open = false;
    /// A press outside the menu closed it: its release is swallowed too.
    bool m_swallowRelease = false;
};

} // namespace coil::widgets
