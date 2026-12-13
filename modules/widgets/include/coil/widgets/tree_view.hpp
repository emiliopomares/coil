#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace coil::widgets {

/// Identifies an item of a TreeView. Chosen by the app; unique within one tree.
struct TreeItemId {
    std::uint64_t value = 0;

    friend constexpr auto operator<=>(TreeItemId, TreeItemId) = default;
};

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
};

/// A list of items in a hierarchy, each row indented by its depth, where items with children fold
/// and unfold (e.g. a scene outliner or a folder tree). Rows of items with children start with an
/// arrow pointing right when folded and down when unfolded; a swatch and the label follow.
///
/// - A primary press on an item's arrow folds or unfolds it; with Alt held, its whole subtree too.
///   A press elsewhere on a row selects its item; below the last row it clears the selection.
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
    create(core::UiContext& context, const render::TextShaper& shaper, TreeViewStyle style);

    /// For create() only (passkey).
    TreeView(ConstructionKey key, core::UiContext& context, const render::TextShaper& shaper,
             TreeViewStyle style);

    /// Shows `roots` and their descendants. Items that were unfolded stay unfolded and the
    /// selection stays if its item is still there (else it is cleared; onSelect is not called).
    /// New items start folded. Fails, leaving the view as it was, if a label cannot be measured.
    /// Precondition: every id is unique.
    [[nodiscard]] Expected<void> setItems(const std::vector<TreeItem>& roots);

    /// Unfolds (or folds) item `id`, without calling onExpand; nothing for an unknown id.
    void setExpanded(TreeItemId id, bool expanded);

    [[nodiscard]] bool isExpanded(TreeItemId id) const;

    /// Selects `id` (nullopt: nothing), unfolding its ancestors and scrolling it into view, without
    /// calling onSelect. An unknown id selects nothing.
    void select(std::optional<TreeItemId> id);

    [[nodiscard]] std::optional<TreeItemId> selected() const noexcept { return m_selected; }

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

    /// The user selected an item, or cleared the selection. Replaces any earlier callback. Called
    /// on the UI thread inside the view's event handling: it must not destroy the view (defer
    /// that).
    void setOnSelect(std::function<void(std::optional<TreeItemId>)> onSelect);
    /// The user activated the selected item (e.g. Enter). As setOnSelect.
    void setOnActivate(std::function<void(TreeItemId)> onActivate);
    /// The user folded (false) or unfolded (true) an item; with Alt, once per item that changed.
    /// As setOnSelect.
    void setOnExpand(std::function<void(TreeItemId, bool)> onExpand);

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

protected:
    /// The widest row and the rows' total height.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    /// Keeps the scroll offset within the rows.
    void arrangeContent(foundation::Rect contentBounds) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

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
    /// Selects `id`, calling onSelect if it changed.
    void choose(std::optional<TreeItemId> id);
    /// Folds or unfolds entry `index` (and with `deep`, its subtree), calling onExpand per change.
    void toggle(std::size_t index, bool deep);
    void setHovered(std::optional<TreeItemId> id);
    [[nodiscard]] core::Reply onPress(foundation::Point position, bool alt);
    [[nodiscard]] core::Reply onNavigate(core::NavigationDirection direction);
    void paintRow(render::Painter& painter, std::size_t row) const;

    const render::TextShaper* m_shaper;
    TreeViewStyle m_style;
    std::vector<Entry> m_entries;
    std::vector<std::size_t> m_rows; ///< Entry indices of the visible rows, top to bottom.
    std::set<TreeItemId> m_expanded;
    std::optional<TreeItemId> m_selected;
    std::optional<TreeItemId> m_hovered;
    float m_scroll = 0.0F;
    bool m_focused = false;
    std::function<void(std::optional<TreeItemId>)> m_onSelect;
    std::function<void(TreeItemId)> m_onActivate;
    std::function<void(TreeItemId, bool)> m_onExpand;
};

} // namespace coil::widgets
