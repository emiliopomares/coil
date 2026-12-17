#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/render/color.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/item_view.hpp>
#include <coil/widgets/label.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace coil::widgets {

/// A column of a TableView.
struct TableColumn {
    std::string title;
    float width = 120.0F;
    /// As narrow as the user can make it.
    float minWidth = 40.0F;
    /// Whether a click on its title asks for the rows in its order.
    bool sortable = true;
};

/// The order of the rows.
struct TableSort {
    std::size_t column = 0;
    bool descending = false;

    friend constexpr bool operator==(TableSort, TableSort) = default;
};

/// The rows a TableView shows; as ItemSource, but with a widget for each cell.
struct TableSource {
    std::function<std::size_t()> count;
    std::function<ItemId(std::size_t)> id;
    /// Makes the widget for a row (first) and column; nullptr shows nothing.
    std::function<std::unique_ptr<core::Widget>(std::size_t, std::size_t)> make;
    std::function<std::string(std::size_t)> name;
};

struct TableViewStyle {
    TextStyle title;
    render::Color header = render::Color::fromRgba8(0x2E, 0x2E, 0x36);
    render::Color hoveredTitle = render::Color::fromRgba8(0x3A, 0x3A, 0x44);
    /// Between the columns, in the header.
    render::Color line = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    /// The arrow that shows the order.
    render::Color arrow = render::Color::fromRgba8(0x9A, 0x9A, 0xA6);
    float headerHeight = 24.0F;
    float rowHeight = 24.0F;
    /// At the left and right of titles and cells.
    float cellPadding = 8.0F;
    ItemViewStyle rows;
};

/// Rows in columns, under a header with their titles. A drag on the line right of a title changes
/// the column's width; the last column also takes the width that is left. A click on a title asks
/// for the rows in that column's order, and the next click for the reverse: the app sorts its data
/// and calls rows().refresh(). Columns that do not fit are cut off.
///
/// Selection, the keyboard and scrolling are those of rows(). UI thread only. Borrows `shaper`,
/// which must outlive the table.
class TableView final : public core::Widget {
    struct ConstructionKey {
        explicit ConstructionKey() = default;
    };

public:
    /// Fails if a title cannot be measured. Preconditions: `source.count` and `source.make` are
    /// set; there is a column; its widths are finite, with 0 < minWidth <= width.
    [[nodiscard]] static foundation::Expected<std::unique_ptr<TableView>>
    create(core::UiContext& context, const render::TextShaper& shaper,
           std::vector<TableColumn> columns, TableSource source,
           SelectionMode mode = SelectionMode::Single, const TableViewStyle& style = {});

    class Header;

    /// For create() only (passkey).
    TableView(ConstructionKey key, core::UiContext& context, std::vector<TableColumn> columns,
              TableSource source, SelectionMode mode, const TableViewStyle& style);

    /// The list of rows: their selection, activation and refresh.
    [[nodiscard]] ListView& rows() const noexcept { return *m_rows; }

    /// The width the user or the app gave the column; the last one may be drawn wider.
    /// Precondition: the column exists.
    [[nodiscard]] float columnWidth(std::size_t column) const;
    /// Not narrower than the column's minWidth.
    void setColumnWidth(std::size_t column, float width);

    /// The column's title in the header (from the last layout).
    [[nodiscard]] foundation::Rect titleBounds(std::size_t column) const;

    /// The order shown in the header; the app keeps its rows in it.
    [[nodiscard]] std::optional<TableSort> sort() const noexcept { return m_sort; }

    void setSort(std::optional<TableSort> sort);

    /// The user asked for another order, which sort() already gives. Runs inside event handling: it
    /// must not destroy the table.
    void setOnSort(std::function<void(TableSort)> onSort) { m_onSort = std::move(onSort); }

protected:
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void arrangeContent(foundation::Rect contentBounds) override;

private:
    class Row;

    /// Where the column is in a table `total` wide: its left edge and its width.
    [[nodiscard]] std::pair<float, float> span(std::size_t column, float total) const;
    void sortBy(std::size_t column);

    TableViewStyle m_style;
    std::vector<TableColumn> m_columns;
    std::optional<TableSort> m_sort;
    std::function<void(TableSort)> m_onSort;
    Header* m_header = nullptr; ///< A child.
    ListView* m_rows = nullptr; ///< A child.
};

} // namespace coil::widgets
