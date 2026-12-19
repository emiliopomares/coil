#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/line_editor.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace coil::widgets {

/// Identifies an item of a TreeView. Chosen by the app; unique within one tree.
using TreeItemId = ItemId;

/// One item of a tree view and the items under it.
struct TreeItem {
    TreeItemId id;
    std::string label;
    /// A small square of this colour before the label (e.g. the colour of the item's kind).
    std::optional<render::Color> swatch;
    std::vector<TreeItem> children;
};

/// How a tree view looks.
struct TreeViewStyle {
    TextStyle text;
    /// Fills the view behind the rows; transparent draws nothing.
    render::Color background = render::Color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
    render::Color hoveredRow = render::Color::fromRgba8(0x2E, 0x2E, 0x3A);
    /// The selected row while the view does not have focus.
    render::Color selectedRow = render::Color::fromRgba8(0x3A, 0x3A, 0x48);
    /// The selected row while the view has focus.
    render::Color focusedSelectedRow = render::Color::fromRgba8(0x2B, 0x4F, 0x86);
    /// The fold arrow.
    render::Color disclosure = render::Color::fromRgba8(0x9A, 0x9A, 0xA6);
    /// The vertical lines that join an item's children, one DIP wide.
    render::Color guide = render::Color::fromRgba8(0x33, 0x33, 0x3D);
    /// Where what is dragged would go: around an item, or a line between two.
    render::Color dropMark = render::Color::fromRgba8(0x4C, 0x9A, 0xFF);
    float rowHeight = 24.0F;
    /// The room each level of depth adds; an item's fold arrow is centred in the first `indent`
    /// DIPs of its row (after its depth).
    float indent = 16.0F;
    /// The fold arrow's width when closed (pointing right).
    float disclosureSize = 7.0F;
    float swatchSize = 8.0F;
    /// Between the view's left edge and the first level, and between the swatch and the label.
    float padding = 6.0F;
    /// Rows scrolled per wheel step.
    float scrollRows = 3.0F;
    /// The field in which an item gets another name; its text looks like the labels.
    TextFieldStyle rename;
};

/// A list of items in a hierarchy, each row indented by its depth, where items with children fold
/// and unfold (e.g. a scene outliner or a folder tree). Rows of items with children start with an
/// arrow pointing right when folded and down when unfolded; a swatch and the label follow.
///
/// - A primary press on an item's arrow folds or unfolds it; with Alt held, its whole subtree too.
///   A press elsewhere on a row selects its item; below the last row it clears the selection.
/// - With several items selectable, the platform's command modifier adds or removes an item, Shift
///   selects the rows up to it, and the Select edits extend the selection.
/// - With setRename, a double click on a label edits it in place: Enter or a press elsewhere takes
///   the new name, and Escape leaves the old one.
/// - When focused: Navigate Up and Down select the row above or below. Right unfolds the selected
///   item, or if it is unfolded selects its first child; Left folds it, or if it is folded (or has
///   no children) selects its parent. Activate reports the selected item.
/// - The wheel scrolls the rows when they do not fit; selecting by keyboard scrolls the selected
///   row into view.
///
/// Focusable. Automation: role Tree, name = the selected item's label, focused state. UI thread
/// only. Borrows `shaper`, which must outlive the view.
class TreeView : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// An empty tree. Precondition: on the context's UI thread; the style's sizes are finite,
    /// rowHeight and indent are > 0 and the others >= 0.
    [[nodiscard]] static std::unique_ptr<TreeView>
    create(core::UiContext& context, const render::TextShaper& shaper, TreeViewStyle style,
           SelectionMode mode = SelectionMode::Single);

    /// For create() only (passkey).
    TreeView(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
             TreeViewStyle style, SelectionMode mode);

    /// Shows `roots` and their descendants. Items that were unfolded stay unfolded and the
    /// selection stays if its item is still there (else it is cleared; onSelect is not called).
    /// New items start folded. Fails, leaving the view as it was, if a label cannot be measured.
    /// Precondition: every id is unique.
    [[nodiscard]] Expected<void> setItems(const std::vector<TreeItem>& roots);

    /// Shows only the items that `accepts`, all unfolded, and those they are in; nullptr (the
    /// default) shows all items, folded as they were. setItems asks again. While it is set, items
    /// do not fold.
    void setFilter(std::function<bool(const std::string& label)> accepts);

    /// Unfolds (or folds) item `id`, without calling onExpand; nothing for an unknown id.
    void setExpanded(TreeItemId id, bool expanded);

    [[nodiscard]] bool isExpanded(TreeItemId id) const;

    /// Selects `id` (nullopt: nothing), unfolding its ancestors and scrolling it into view, without
    /// calling onSelect. An unknown id selects nothing.
    void select(std::optional<TreeItemId> id);

    /// Selects those of `ids` that exist, without calling onSelect or scrolling.
    void selectItems(std::vector<TreeItemId> ids);

    /// The current item if it is selected: in Single mode, the selected one.
    [[nodiscard]] std::optional<TreeItemId> selected() const;

    [[nodiscard]] const ItemSelection& selection() const noexcept { return m_selection; }

    /// Lets the user rename items. `onRename` gets the item and its new name, never empty or the
    /// old one; the app then calls setItems. Runs as setOnSelect's callback. `clipboard` may be
    /// nullptr and must outlive the view.
    void setRename(std::function<void(TreeItemId, const std::string&)> onRename,
                   platform::Clipboard* clipboard);

    /// Opens the field for item `id`'s name and returns it, for the caller to focus; nullopt if
    /// the item has no row or setRename was not called. Outside event handling only.
    [[nodiscard]] std::optional<core::WidgetHandle> beginRename(TreeItemId id);

    /// The item whose name is being edited.
    [[nodiscard]] std::optional<TreeItemId> renaming() const noexcept { return m_renaming; }

    /// The items with a row, top to bottom: the roots and the children of unfolded items.
    [[nodiscard]] std::vector<TreeItemId> visibleItems() const;

    /// The depth of item `id` (0 for a root), or nullopt for an unknown id.
    [[nodiscard]] std::optional<std::size_t> depthOf(TreeItemId id) const;

    /// Item `id`'s row (from the last layout, scrolled; it may lie outside the view), or nullopt if
    /// it has no row.
    [[nodiscard]] std::optional<foundation::Rect> rowBounds(TreeItemId id) const;

    /// Where item `id`'s fold arrow is pressed, or nullopt if it has no row or no children.
    [[nodiscard]] std::optional<foundation::Rect> disclosureBounds(TreeItemId id) const;

    /// How far the rows are scrolled up, in DIPs.
    [[nodiscard]] float scrollOffset() const noexcept { return m_scroll; }

    /// The user changed the selection; gets selected(). Replaces any earlier callback. Called
    /// on the UI thread inside the view's event handling: it must not destroy the view (defer
    /// that).
    void setOnSelect(std::function<void(std::optional<TreeItemId>)> onSelect);
    /// The user activated the selected item (e.g. Enter). As setOnSelect.
    void setOnActivate(std::function<void(TreeItemId)> onActivate);
    /// The user folded (false) or unfolded (true) an item; with Alt, once per item that changed.
    /// As setOnSelect.
    void setOnExpand(std::function<void(TreeItemId, bool)> onExpand);

    /// Lets items be dragged out of the view, and things dropped on it. With several items
    /// selected, a press on one of them keeps them all until it is released there.
    void setDragging(ItemDragging dragging) { m_dragging = std::move(dragging); }

    [[nodiscard]] std::optional<core::DragPayload> startDrag(foundation::Point position) override;
    [[nodiscard]] bool dragOver(const core::DragEvent& event) override;
    void dragLeft() override;
    void takeDrop(const core::DragEvent& event) override;

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// The widest row and the rows' total height.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Keeps the scroll offset within the rows.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;
    /// The items with a row ("item#<id>", role TreeItem, offering "press"), each holding the rows
    /// of its unfolded children and, if it has children, its fold arrow ("disclosure", role
    /// Button). Rows scrolled out of view are hidden.
    [[nodiscard]] std::vector<core::AutomationPart> automationParts() const override;

private:
    /// One item, in depth-first order: its subtree is the entries [index + 1, end).
    struct Entry {
        TreeItemId id;
        std::string label;
        std::optional<render::Color> swatch;
        render::MeasuredText text;
        std::size_t depth = 0;
        std::optional<std::size_t> parent;
        std::size_t end = 0;

        [[nodiscard]] bool hasChildren(std::size_t index) const noexcept { return end > index + 1; }
    };

    [[nodiscard]] const Entry& entry(std::size_t index) const;
    [[nodiscard]] std::optional<std::size_t> indexOf(TreeItemId id) const;
    /// Whether what is in entry `index` has rows.
    [[nodiscard]] bool isOpen(std::size_t index) const;
    /// The row of entry `index`, if it has one.
    [[nodiscard]] std::optional<std::size_t> rowOf(std::size_t index) const;
    /// The entry of row `row`. Precondition: row < m_rows.size().
    [[nodiscard]] std::size_t entryOfRow(std::size_t row) const;
    [[nodiscard]] foundation::Rect rowRect(std::size_t row) const noexcept;
    /// The left edge of the fold arrow's room for an item at `depth`.
    [[nodiscard]] float levelLeft(std::size_t depth) const noexcept;
    [[nodiscard]] std::optional<std::size_t> rowAt(foundation::Point position) const;
    /// Rebuilds the visible rows after a fold changed, keeping the scroll in range.
    void rebuildRows();
    void clampScroll();
    void scrollIntoView(std::size_t row);
    class NameField;

    /// Where a drop would go.
    struct Mark {
        std::optional<ItemId> item;
        DropPlace place = DropPlace::On;

        friend bool operator==(const Mark&, const Mark&) = default;
    };

    void setMark(std::optional<Mark> mark);

    /// Repaints, and calls onSelect if the selection changed.
    void changed(bool selectionChanged);
    /// Selects `id`, calling onSelect if it changed.
    void choose(std::optional<TreeItemId> id);
    /// Selects the rows from the anchor to `row`.
    void extendTo(std::size_t row);
    /// Moves the current item by `by` rows, staying within them.
    void moveBy(std::ptrdiff_t by, bool extend);
    /// The edit ended, with a new name unless it was given up.
    void endRename(const std::optional<std::string>& name);
    /// The left edge of the item's label.
    [[nodiscard]] float labelLeft(const Entry& item) const noexcept;
    void arrangeNameField();
    /// Folds or unfolds entry `index` (and with `deep`, its subtree), calling onExpand per change.
    void toggle(std::size_t index, bool deep);
    void setHovered(std::optional<TreeItemId> id);
    [[nodiscard]] core::Reply onPress(const core::PointerDown& down);
    [[nodiscard]] core::Reply onRelease(const core::PointerUp& up);
    void paintMark(render::Painter& painter, foundation::Rect row, float left,
                   DropPlace place) const;
    [[nodiscard]] core::Reply onEdit(core::EditAction action);
    [[nodiscard]] core::Reply onNavigate(core::NavigationDirection direction);
    void paintRow(render::Painter& painter, std::size_t row) const;
    /// The parts of the children of entry `parent` (of the roots for none) that have rows.
    [[nodiscard]] std::vector<core::AutomationPart>
    partsUnder(std::optional<std::size_t> parent) const;

    const render::TextShaper* m_shaper;
    TreeViewStyle m_style;
    std::vector<Entry> m_entries;
    std::vector<std::size_t> m_rows; ///< Entry indices of the visible rows, top to bottom.
    std::set<TreeItemId> m_expanded;
    std::function<bool(const std::string&)> m_filter;
    std::set<std::size_t>
        m_unfiltered; ///< While filtered: the entries with rows of what is in them.
    ItemSelection m_selection;
    std::optional<TreeItemId> m_hovered;
    float m_scroll = 0.0F;
    bool m_focused = false;
    ItemDragging m_dragging;
    std::optional<Mark> m_mark;
    /// Pressed while selected with others: the only one left when it is released.
    std::optional<TreeItemId> m_pressed;
    std::function<void(std::optional<TreeItemId>)> m_onSelect;
    std::function<void(TreeItemId)> m_onActivate;
    std::function<void(TreeItemId, bool)> m_onExpand;
    std::function<void(TreeItemId, const std::string&)> m_onRename;
    platform::Clipboard* m_clipboard = nullptr;
    std::optional<TreeItemId> m_renaming;
    NameField* m_nameField = nullptr; ///< A child, until the layout after the edit ended.
};

} // namespace coil::widgets
