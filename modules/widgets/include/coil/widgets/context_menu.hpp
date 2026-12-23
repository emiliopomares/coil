#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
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
    /// Draws a tick before the label. Any item of a menu that sets it, true or false, makes room
    /// for ticks in front of all its labels.
    std::optional<bool> checked = std::nullopt;
    /// Optional 16x16 icon surface drawn before the label. Any item in a menu that sets it
    /// reserves a uniform icon column across that menu level so labels stay aligned.
    std::optional<render::SurfaceId> icon = std::nullopt;
    /// Shown dimmed at the right edge, e.g. "Ctrl+D". Only text: it binds no key.
    std::string shortcut;
    /// Opens beside the item when the pointer or the Right key gets there. Such an item is not
    /// chosen itself: its onChoose is not called.
    std::vector<MenuItem> submenu;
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
    /// The room for ticks and for submenu arrows, where a menu has them.
    float markRoom = 18.0F;
    /// The least room between a label and its shortcut.
    float shortcutGap = 24.0F;
    /// Between the menu's top and bottom edges and its rows.
    float menuPadding = 4.0F;
    /// The narrowest the menu gets.
    float minWidth = 140.0F;
    /// Under it; none by default.
    render::Shadow shadow;
};

/// A popup list of actions opened at a point, e.g. where an OpenContextMenu intent landed. Place
/// it over the widgets it may cover (e.g. the last child of a stacking root that covers the
/// window). Closed, it draws nothing and lets every point through. open() shows the items with
/// their top-left corner at the point, moved left and up as needed to stay inside its bounds.
/// While open it takes every pointer intent in its bounds: the pointer highlights the enabled item
/// under it, a release on an enabled item closes the menu and calls the item's onChoose, and a
/// press outside the menu closes it (and goes no further). While open it is focusable; when
/// focused, Navigate Up/Down moves the highlight over the enabled items, Activate chooses the
/// highlighted one, Right opens its submenu, Left closes the last submenu and Cancel closes the
/// last submenu or the menu. Submenus open to the right of their item, or to the left of their
/// menu where there is no room. Where the menu would stick out of its bounds and popup windows are
/// available (UiContext::popupWindowsAvailable), it is not moved: it and its submenus go past the
/// edge in a popup window of their own, square and without a shadow. Automation: role Menu, name =
/// the highlighted item's label (in the last open submenu that has one), enabled while open, with
/// the open items as parts (automationParts). UI
/// thread only. Borrows `shaper`, which must outlive the menu.
class ContextMenu : public core::Widget {
protected:
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Precondition: on the context's UI thread; the style's sizes are finite and >= 0.
    [[nodiscard]] static std::unique_ptr<ContextMenu>
    create(core::UiContext& context, const render::TextShaper& shaper, ContextMenuStyle style);

    /// For create() and derived classes (passkey).
    ContextMenu(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
                ContextMenuStyle style);

    /// Opens the menu at `at` (root DIPs) with `items`, replacing any open menu, with nothing
    /// highlighted. Fails, leaving the menu as it was, if a label cannot be measured.
    /// Precondition: `items` is not empty.
    [[nodiscard]] Expected<void> open(foundation::Point at, std::vector<MenuItem> items);

    /// Closes the menu, if open, without choosing.
    void close();

    [[nodiscard]] bool isOpen() const noexcept { return m_open; }

    /// How many menus show: 0 while closed, 1 for the menu alone, one more for each open submenu.
    /// Below, `level` 0 is the menu, 1 the submenu open in it, and so on.
    [[nodiscard]] std::size_t openLevels() const noexcept { return m_open ? m_levels.size() : 0; }

    /// The items of the open (or last opened) menu. Precondition (also below): `level` is 0 and the
    /// menu was opened, or `level` < openLevels().
    [[nodiscard]] std::size_t itemCount(std::size_t level = 0) const;

    /// Precondition: `index` < itemCount(level).
    [[nodiscard]] const MenuItem& item(std::size_t index, std::size_t level = 0) const;

    [[nodiscard]] std::optional<std::size_t> highlighted(std::size_t level = 0) const;

    /// The menu's rectangle (from the last layout), or nullopt while closed or not that deep.
    [[nodiscard]] std::optional<foundation::Rect> menuBounds(std::size_t level = 0) const;

    /// Item `index`'s row while open. Precondition: `index` < itemCount(level).
    [[nodiscard]] std::optional<foundation::Rect> itemBounds(std::size_t index,
                                                             std::size_t level = 0) const;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// Never while closed; while open, every point in its bounds, so presses outside the menu
    /// close it.
    [[nodiscard]] bool hitTest(foundation::Point position) const override;
    void paint(render::Painter& painter) const override;
    /// Asks for a popup window while it goes past its bounds (see the class).
    void arrangeContent(foundation::Rect contentBounds) override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;
    /// While open, its items ("item#<index>", role MenuItem, offering "press"), with the items of
    /// an open submenu inside the item it belongs to.
    [[nodiscard]] std::vector<core::AutomationPart> automationParts() const override;

private:
    /// One open menu: the first, or a submenu of the one before it.
    struct Level {
        std::vector<MenuItem> items;
        std::vector<render::MeasuredText> labels;
        std::vector<render::MeasuredText> shortcuts; ///< Empty where an item has none.
        std::optional<std::size_t> highlighted;
    };

    /// An item by its menu and its place there.
    struct ItemRef {
        std::size_t level = 0;
        std::size_t index = 0;
    };

    /// `items` with their texts measured. Fails if one cannot be, in a submenu too.
    [[nodiscard]] Expected<Level> measured(std::vector<MenuItem> items) const;
    [[nodiscard]] float rowHeight(const Level& level) const noexcept;
    /// The height of the separator above `item`, the `index`th, or 0.
    [[nodiscard]] float separatorRoom(const MenuItem& item, std::size_t index) const;
    [[nodiscard]] foundation::Size menuSize(const Level& level) const;
    [[nodiscard]] float tickRoom(const Level& level) const;
    [[nodiscard]] float iconRoom(const Level& level) const;
    [[nodiscard]] std::optional<ItemRef> itemAt(foundation::Point position) const;
    /// Closes the submenus deeper than `level`, then highlights `index` there.
    void highlight(std::size_t level, std::optional<std::size_t> index);
    /// Opens the submenu of the item highlighted in the last menu, if it has one.
    bool openSubmenu();
    /// What the pointer at `position` does to highlights and submenus.
    void pointAt(foundation::Point position);
    void paintLevel(render::Painter& painter, std::size_t level) const;
    void paintItem(render::Painter& painter, const Level& level, std::size_t index,
                   foundation::Rect row) const;
    [[nodiscard]] core::Reply onPointer(const core::Intent& intent);
    [[nodiscard]] core::Reply onKey(const core::Intent& intent);
    [[nodiscard]] core::Reply onNavigate(core::NavigationDirection direction);
    /// Moves the highlight of the last menu to the next (or previous) enabled item.
    void step(bool forward);
    /// Closes the menu and calls the item's onChoose, or opens its submenu.
    void choose(ItemRef chosen);
    /// The parts of the items of menu `level` and of the submenus open past it.
    [[nodiscard]] std::vector<core::AutomationPart> partsOf(std::size_t level) const;

    const render::TextShaper* m_shaper;
    ContextMenuStyle m_style;
    /// Whether the menu would stick out of its bounds and goes past them, in a popup window.
    [[nodiscard]] bool isLifted() const;

    std::vector<Level> m_levels; ///< Empty until the menu is first opened.
    foundation::Point m_at;
    bool m_open = false;
    /// A press outside the menu closed it: its release is swallowed too.
    bool m_swallowRelease = false;
};

} // namespace coil::widgets
