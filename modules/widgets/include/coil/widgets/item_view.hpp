#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/scroll_view.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace coil::widgets {

/// The items an ItemView shows: the app's data, asked for by place. Called on the UI thread; `make`
/// is called during layout and must not change the widgets around the view.
struct ItemSource {
    std::function<std::size_t()> count;
    /// The id of the item at an index. Empty: the index itself, for lists that only grow.
    std::function<ItemId(std::size_t)> id;
    /// Makes the widget for the item at an index; nullptr shows nothing.
    std::function<std::unique_ptr<core::Widget>(std::size_t)> make;
    /// The item's name for automation. May be empty.
    std::function<std::string(std::size_t)> name;
};

struct ItemViewStyle {
    /// Transparent colours draw nothing.
    render::Color background = render::Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
    /// Behind every second row.
    render::Color stripe = render::Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
    render::Color hovered = render::Color::fromRgba8(0x2E, 0x2E, 0x3A);
    /// Behind selected items while the view does not have focus.
    render::Color selected = render::Color::fromRgba8(0x3A, 0x3A, 0x48);
    render::Color focusedSelected = render::Color::fromRgba8(0x2B, 0x4F, 0x86);
    /// Where what is dragged would go: around an item, or a line between two.
    render::Color dropMark = render::Color::fromRgba8(0x4C, 0x9A, 0xFF);
    /// Of the fills behind items.
    float cornerRadius = 0.0F;
    ScrollBarStyle bar;
    /// DIPs per wheel step.
    float step = 48.0F;
};

/// Equal cells in rows, filled left to right and then down. Positions are in the content, from its
/// top left corner, in double precision since a long list is longer than a float can tell apart.
struct ItemGrid {
    std::size_t count = 0;
    std::size_t columns = 1; ///< At least 1.
    foundation::Size cell;   ///< Larger than 0 both ways.
    float gap = 0.0F;        ///< Between cells, both ways.

    [[nodiscard]] std::size_t rows() const;
    [[nodiscard]] double height() const;
    [[nodiscard]] double top(std::size_t index) const;
    [[nodiscard]] float left(std::size_t index) const;
    /// The items [first, second) in the rows that touch `height` DIPs from `offset`.
    [[nodiscard]] std::pair<std::size_t, std::size_t> visible(double offset, double height) const;
    [[nodiscard]] std::optional<std::size_t> at(float x, double y) const;
};

/// Base of ListView and TileView: items in equal cells that scroll. Only the items in view have a
/// widget, made when they come into view and destroyed when they leave it, so the number of items
/// costs nothing. What must outlast that belongs to the app's data, not to the widgets.
///
/// - A primary press selects an item, and below the last one clears the selection. With several
///   selectable, the platform's command modifier adds or removes an item and Shift selects up to
///   it. A double click activates the item. A secondary press selects an item that is not selected.
///   What an item's own widgets handle does none of this.
/// - When focused: Navigate moves the selection, as do the page and line edits; their Select forms
///   extend it, and SelectAll selects everything. Activate activates the current item.
///
/// Focusable. Automation: role List, with a ListItem for each item in view. UI thread only.
/// Callbacks run inside the view's event handling: they must not destroy the view.
class ItemView : public core::Widget {
public:
    /// Asks the source again, after its data changed. The selection keeps the items that still
    /// exist, without calling setOnSelect; every widget is made anew.
    void refresh();

    [[nodiscard]] const ItemSelection& selection() const noexcept { return m_selection; }

    /// Selects `ids` (those that exist), without calling setOnSelect.
    void select(std::vector<ItemId> ids);

    /// Scrolls as little as needed to show the item. Precondition: index < count. Before the first
    /// layout it takes effect there.
    void scrollTo(std::size_t index);

    [[nodiscard]] std::size_t count() const noexcept { return m_count; }

    [[nodiscard]] double scrollOffset() const noexcept { return m_offset; }

    /// Where the item is (from the last layout); it may lie outside the view.
    [[nodiscard]] foundation::Rect itemBounds(std::size_t index) const;
    /// The item at `position` (root coordinates, DIPs) in the view.
    [[nodiscard]] std::optional<std::size_t> itemAt(foundation::Point position) const;
    /// The widget that `make` made for the item, or nullptr while it is out of view.
    [[nodiscard]] core::Widget* widgetOf(std::size_t index) const;

    /// The user changed the selection.
    void setOnSelect(std::function<void()> onSelect) { m_onSelect = std::move(onSelect); }

    void setOnActivate(std::function<void(std::size_t)> onActivate) {
        m_onActivate = std::move(onActivate);
    }

    /// The user asked for the actions at a position, on an item or beside them all. Without a
    /// callback the widgets around the view are asked.
    void setOnContextMenu(std::function<void(foundation::Point)> onContextMenu) {
        m_onContextMenu = std::move(onContextMenu);
    }

    /// Lets items be dragged out of the view, and things dropped on it. With several items
    /// selected, a press on one of them keeps them all until it is released there.
    void setDragging(ItemDragging dragging) { m_dragging = std::move(dragging); }

    [[nodiscard]] std::optional<core::DragPayload> startDrag(foundation::Point position) override;
    [[nodiscard]] bool dragOver(const core::DragEvent& event) override;
    void dragLeft() override;
    void takeDrop(const core::DragEvent& event) override;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    ItemView(core::UiContext& context, ItemSource source, SelectionMode mode, ItemViewStyle style);

    /// The grid for `count` items in a view `width` wide.
    [[nodiscard]] virtual ItemGrid gridFor(std::size_t count, float width) const = 0;

    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    class Slot;

    /// Where a drop would go.
    struct Mark {
        std::optional<ItemId> item;
        DropPlace place = DropPlace::On;

        friend bool operator==(const Mark&, const Mark&) = default;
    };

    void setMark(std::optional<Mark> mark);

    [[nodiscard]] ItemId idOf(std::size_t index) const;
    [[nodiscard]] std::optional<std::size_t> indexOf(std::optional<ItemId> id) const;
    /// The ids of the items [first, last].
    [[nodiscard]] std::vector<ItemId> idsBetween(std::size_t first, std::size_t last) const;
    /// Those of `wanted` that are the id of an item, sorted.
    [[nodiscard]] std::vector<ItemId> existing(std::vector<ItemId> wanted) const;
    /// The whole rows that fit in the view, at least 1.
    [[nodiscard]] std::ptrdiff_t rowsPerPage() const;
    /// What is drawn behind the item.
    [[nodiscard]] render::Color fillOf(std::size_t index, bool hovered) const;
    void setOffset(double offset);
    [[nodiscard]] double maxOffset() const;
    /// Moves the offset so that item `index` is in view.
    void reveal(std::size_t index);
    /// Makes and destroys widgets so that just the items [first, last) have one.
    void keepSlots(std::size_t first, std::size_t last);
    void changed(bool selectionChanged);
    /// Selects up to `index`, from the anchor.
    [[nodiscard]] bool extendTo(std::size_t index);
    void moveTo(std::size_t index, bool extend);
    /// Moves the current item by `by` items, staying within them.
    void moveBy(std::ptrdiff_t by, bool extend);
    [[nodiscard]] core::Reply onPress(const core::PointerDown& down);
    [[nodiscard]] core::Reply onRelease(const core::PointerUp& up);
    [[nodiscard]] core::Reply onNavigate(core::NavigationDirection direction);
    [[nodiscard]] core::Reply onEdit(core::EditAction action);

    ItemSource m_source;
    ItemViewStyle m_style;
    ItemSelection m_selection;
    std::size_t m_count = 0;
    ItemGrid m_grid;
    core::Widget* m_clip;       ///< Holds the slots and cuts them to the view; a child.
    ScrollBar* m_bar;           ///< A child.
    std::vector<Slot*> m_slots; ///< Those of the items from m_first on; children of m_clip.
    std::size_t m_first = 0;
    std::optional<std::size_t> m_reveal; ///< To be in view after the next layout.
    double m_offset = 0.0;
    bool m_focused = false;
    ItemDragging m_dragging;
    std::optional<Mark> m_mark;
    /// Pressed while selected with others: the only one left when it is released.
    std::optional<std::size_t> m_pressed;
    std::function<void()> m_onSelect;
    std::function<void(std::size_t)> m_onActivate;
    std::function<void(foundation::Point)> m_onContextMenu;
};

/// Items in rows of one height, as wide as the view.
class ListView final : public ItemView {
public:
    /// Preconditions: `source.count` and `source.make` are set; rowHeight > 0.
    ListView(core::UiContext& context, ItemSource source, float rowHeight,
             SelectionMode mode = SelectionMode::Single, ItemViewStyle style = {});

protected:
    [[nodiscard]] ItemGrid gridFor(std::size_t count, float width) const override;

private:
    float m_rowHeight;
};

/// Items in tiles of one size, as many beside each other as fit. Left and Right move too.
class TileView final : public ItemView {
public:
    /// Preconditions: as ListView's; the tile is larger than 0 both ways, gap >= 0.
    TileView(core::UiContext& context, ItemSource source, foundation::Size tile, float gap,
             SelectionMode mode = SelectionMode::Single, ItemViewStyle style = {});

protected:
    [[nodiscard]] ItemGrid gridFor(std::size_t count, float width) const override;

private:
    foundation::Size m_tile;
    float m_gap;
};

} // namespace coil::widgets
