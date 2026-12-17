#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_layout.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/item_view.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/table_view.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

using foundation::Point;
using foundation::Rect;
using foundation::Size;
using layout::BoxConstraints;

/// How far from the line between two columns it can be grabbed.
constexpr float kGrab = 4.0F;
/// The arrow's width, and the room it has at the right of its title.
constexpr float kArrow = 7.0F;

/// The part of a column that its title or cell fills.
Rect padded(Rect cell, float padding) {
    return Rect{.origin = {.x = cell.left() + padding, .y = cell.top()},
                .size = {.width = std::max(cell.size.width - (2.0F * padding), 0.0F),
                         .height = cell.size.height}};
}

void place(core::Widget& widget, Rect area) {
    static_cast<void>(widget.measure(BoxConstraints::tight(area.size).value_or(BoxConstraints{})));
    widget.arrange(area);
}

bool isValid(const TableColumn& column) {
    return std::isfinite(column.width) && column.minWidth > 0.0F && column.minWidth <= column.width;
}

} // namespace

/// The titles, and what is done with them.
class TableView::Header final : public core::Widget {
public:
    Header(TableView& table, std::vector<std::unique_ptr<Label>> titles)
        : Widget(table.context())
        , m_table{&table} {
        for (std::unique_ptr<Label>& title : titles) {
            addChild(std::move(title));
        }
    }

    [[nodiscard]] Rect titleArea(std::size_t column) const {
        const auto [left, width] = m_table->span(column, bounds().size.width);
        return Rect{.origin = {.x = bounds().left() + left, .y = bounds().top()},
                    .size = {.width = width, .height = bounds().size.height}};
    }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override {
        const core::Intent& intent = event.intent();
        if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
            return onPress(*down);
        }
        if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
            if (m_drag) {
                m_table->setColumnWidth(m_drag->column,
                                        m_drag->width + move->position.x - m_drag->from);
                return core::Reply::handled();
            }
            hover(lineAt(move->position) ? std::nullopt : sortableAt(move->position));
            return core::Reply::unhandled();
        }
        if (std::holds_alternative<core::PointerLeave>(intent)) {
            hover(std::nullopt);
            return core::Reply::handled();
        }
        if (const auto* up = std::get_if<core::PointerUp>(&intent);
            up != nullptr && up->button == platform::PointerButton::Primary) {
            m_drag.reset();
            if (const auto pressed = std::exchange(m_pressed, std::nullopt);
                pressed && sortableAt(up->position) == pressed) {
                m_table->sortBy(*pressed);
            }
            return core::Reply::handled().releasePointer();
        }
        return core::Reply::unhandled();
    }

    [[nodiscard]] std::optional<platform::CursorShape> cursor(Point position) const override {
        return m_drag || lineAt(position) ? std::optional{platform::CursorShape::ResizeHorizontal}
                                          : std::nullopt;
    }

protected:
    void arrangeContent(Rect /*contentBounds*/) override {
        for (std::size_t column = 0; column < childCount(); ++column) {
            Rect area = padded(titleArea(column), m_table->m_style.cellPadding);
            if (m_table->m_sort && m_table->m_sort->column == column) {
                area.size.width =
                    std::max(area.size.width - kArrow - m_table->m_style.cellPadding, 0.0F);
            }
            place(childAt(column), area);
        }
    }

    void paint(render::Painter& painter) const override {
        const TableViewStyle& style = m_table->m_style;
        painter.fillRect(bounds(), style.header);
        if (m_hovered) {
            painter.fillRect(titleArea(*m_hovered), style.hoveredTitle);
        }
        for (std::size_t column = 0; column + 1 < childCount(); ++column) {
            painter.fillRect(
                Rect{.origin = {.x = titleArea(column).right() - 1.0F, .y = bounds().top()},
                     .size = {.width = 1.0F, .height = bounds().size.height}},
                style.line);
        }
        if (m_table->m_sort) {
            paintArrow(painter, *m_table->m_sort);
        }
    }

private:
    struct Drag {
        std::size_t column;
        float from;  ///< Where the pointer was.
        float width; ///< The column's, then.
    };

    void paintArrow(render::Painter& painter, TableSort sort) const {
        const Rect area = padded(titleArea(sort.column), m_table->m_style.cellPadding);
        const float right = area.right();
        const float middle = area.top() + (area.size.height / 2.0F);
        // Its base, and from there its tip: up for ascending.
        const float half = kArrow / 4.0F;
        const float base = sort.descending ? middle - half : middle + half;
        const float tip = sort.descending ? middle + half : middle - half;
        render::Path arrow;
        arrow.moveTo({.x = right - kArrow, .y = base})
            .lineTo({.x = right, .y = base})
            .lineTo({.x = right - (kArrow / 2.0F), .y = tip})
            .close();
        painter.fillPath(arrow, m_table->m_style.arrow);
    }

    /// The column whose right edge, which is not the table's, is at `position`.
    [[nodiscard]] std::optional<std::size_t> lineAt(Point position) const {
        // From the right: a column made narrow stays reachable.
        for (std::size_t column = childCount() - 1; column > 0; --column) {
            if (std::abs(titleArea(column - 1).right() - position.x) <= kGrab) {
                return column - 1;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::size_t> sortableAt(Point position) const {
        for (std::size_t column = 0; column < childCount(); ++column) {
            const Rect area = titleArea(column);
            const bool inside = position.x >= area.left() && position.x < area.right() &&
                                position.y >= area.top() && position.y < area.bottom();
            if (inside) {
                return m_table->m_columns.at(column).sortable ? std::optional{column}
                                                              : std::nullopt;
            }
        }
        return std::nullopt;
    }

    void hover(std::optional<std::size_t> column) {
        if (column != m_hovered) {
            m_hovered = column;
            invalidate();
        }
    }

    [[nodiscard]] core::Reply onPress(const core::PointerDown& down) {
        if (down.button != platform::PointerButton::Primary) {
            return core::Reply::unhandled();
        }
        if (const std::optional<std::size_t> line = lineAt(down.position)) {
            m_drag = Drag{
                .column = *line, .from = down.position.x, .width = m_table->columnWidth(*line)};
        } else {
            m_pressed = sortableAt(down.position);
        }
        return core::Reply::handled().capturePointer();
    }

    TableView* m_table;
    std::optional<Drag> m_drag;
    std::optional<std::size_t> m_pressed;
    std::optional<std::size_t> m_hovered;
};

/// The cells of a row in view, one child for each column.
class TableView::Row final : public core::Widget {
public:
    Row(const TableView& table, const TableSource& source, std::size_t index)
        : Widget(table.context())
        , m_table{&table} {
        for (std::size_t column = 0; column < table.m_columns.size(); ++column) {
            std::unique_ptr<core::Widget> cell = source.make(index, column);
            m_cells.push_back(cell ? &addChild(std::move(cell)) : nullptr);
        }
    }

protected:
    void arrangeContent(Rect contentBounds) override {
        for (std::size_t column = 0; column < m_cells.size(); ++column) {
            if (core::Widget* const cell = m_cells.at(column)) {
                const auto [left, width] = m_table->span(column, contentBounds.size.width);
                place(*cell, padded({.origin = {.x = contentBounds.left() + left,
                                                .y = contentBounds.top()},
                                     .size = {.width = width, .height = contentBounds.size.height}},
                                    m_table->m_style.cellPadding));
            }
        }
    }

private:
    const TableView* m_table;
    std::vector<core::Widget*> m_cells; ///< Children; nullptr for an empty cell.
};

foundation::Expected<std::unique_ptr<TableView>>
TableView::create(core::UiContext& context, const render::TextShaper& shaper,
                  std::vector<TableColumn> columns, TableSource source, SelectionMode mode,
                  const TableViewStyle& style) {
    std::vector<std::unique_ptr<Label>> titles;
    titles.reserve(columns.size());
    for (const TableColumn& column : columns) {
        foundation::Expected<std::unique_ptr<Label>> title =
            Label::create(context, shaper, style.title, column.title);
        if (!title) {
            return std::unexpected{title.error()};
        }
        (*title)->setFlow(render::TextFlow::Ellipsis);
        titles.push_back(std::move(*title));
    }
    auto table = std::make_unique<TableView>(ConstructionKey{}, context, std::move(columns),
                                             std::move(source), mode, style);
    table->m_header = &table->addChild(std::make_unique<Header>(*table, std::move(titles)));
    return table;
}

TableView::TableView(ConstructionKey /*key*/, core::UiContext& context,
                     std::vector<TableColumn> columns, TableSource source, SelectionMode mode,
                     const TableViewStyle& style)
    : Widget(context)
    , m_style{style}
    , m_columns{std::move(columns)} {
    COIL_EXPECTS(!m_columns.empty() && std::ranges::all_of(m_columns, isValid));
    COIL_EXPECTS(source.make);
    ItemSource rows{.count = source.count, .id = source.id, .make = {}, .name = source.name};
    rows.make = [this, cells = std::move(source)](std::size_t index) {
        return std::make_unique<Row>(*this, cells, index);
    };
    m_rows = &addChild(
        std::make_unique<ListView>(context, std::move(rows), style.rowHeight, mode, style.rows));
}

float TableView::columnWidth(std::size_t column) const {
    return m_columns.at(column).width;
}

void TableView::setColumnWidth(std::size_t column, float width) {
    TableColumn& changed = m_columns.at(column);
    const float to = std::max(width, changed.minWidth);
    if (to != changed.width) {
        changed.width = to;
        invalidate();
    }
}

std::pair<float, float> TableView::span(std::size_t column, float total) const {
    float left = 0.0F;
    for (std::size_t before = 0; before < column; ++before) {
        left += m_columns.at(before).width;
    }
    const float width = m_columns.at(column).width;
    return {left, column + 1 == m_columns.size() ? std::max(width, total - left) : width};
}

Rect TableView::titleBounds(std::size_t column) const {
    COIL_EXPECTS(column < m_columns.size());
    return m_header->titleArea(column);
}

void TableView::setSort(std::optional<TableSort> sort) {
    COIL_EXPECTS(!sort || sort->column < m_columns.size());
    if (sort != m_sort) {
        m_sort = sort;
        invalidate();
    }
}

void TableView::sortBy(std::size_t column) {
    const bool again = m_sort && m_sort->column == column;
    const TableSort sort{.column = column, .descending = again && !m_sort->descending};
    setSort(sort);
    if (m_onSort) {
        m_onSort(sort);
    }
}

Size TableView::measureContent(const BoxConstraints& constraints) {
    float width = 0.0F;
    for (const TableColumn& column : m_columns) {
        width += column.width;
    }
    const BoxConstraints rows =
        BoxConstraints::create(0.0F, constraints.maxWidth(), 0.0F,
                               std::max(constraints.maxHeight() - m_style.headerHeight, 0.0F))
            .value_or(BoxConstraints{});
    return constraints.constrain(
        Size{.width = width, .height = m_style.headerHeight + m_rows->measure(rows).height});
}

void TableView::arrangeContent(Rect contentBounds) {
    const Size size = contentBounds.size;
    const float header = std::min(m_style.headerHeight, size.height);
    place(*m_header,
          Rect{.origin = contentBounds.origin, .size = {.width = size.width, .height = header}});
    place(*m_rows, Rect{.origin = {.x = contentBounds.left(), .y = contentBounds.top() + header},
                        .size = {.width = size.width, .height = size.height - header}});
}

} // namespace coil::widgets
