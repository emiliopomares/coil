#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/tree_view.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

[[nodiscard]] bool contains(foundation::Rect rect, foundation::Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() &&
           point.x < rect.left() + rect.size.width && point.y < rect.top() + rect.size.height;
}

[[nodiscard]] bool validLength(float value) noexcept {
    return std::isfinite(value) && value >= 0.0F;
}

[[nodiscard]] bool validStyle(const TreeViewStyle& style) noexcept {
    return validLength(style.rowHeight) && style.rowHeight > 0.0F && validLength(style.indent) &&
           style.indent > 0.0F && validLength(style.disclosureSize) &&
           validLength(style.swatchSize) && validLength(style.padding) &&
           validLength(style.scrollRows);
}

/// A flattened item before it is measured: where it sits and what it shows.
struct Flat {
    const TreeItem* item;
    std::size_t depth;
    std::optional<std::size_t> parent;
    std::size_t end;
};

/// Appends `item` and its descendants in depth-first order.
void flatten(const TreeItem& item, std::size_t depth, std::optional<std::size_t> parent,
             std::vector<Flat>& out) {
    const std::size_t index = out.size();
    out.push_back(Flat{.item = &item, .depth = depth, .parent = parent, .end = 0});
    for (const TreeItem& child : item.children) {
        flatten(child, depth + 1, index, out);
    }
    out.at(index).end = out.size();
}

/// How the field for a name looks: its text as the labels'.
TextFieldStyle nameStyle(const TreeViewStyle& style) {
    TextFieldStyle field = style.rename;
    field.text = style.text;
    return field;
}

} // namespace

/// The field over the label of the item that is renamed.
class TreeView::NameField final : public LineEditor {
public:
    explicit NameField(TreeView& tree)
        : LineEditor(tree.context(), *tree.m_shaper, tree.m_clipboard, nameStyle(tree.m_style))
        , m_tree{&tree} {}

    [[nodiscard]] bool show(const std::string& name) { return showText(name).has_value(); }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override {
        const core::Intent& intent = event.intent();
        const auto* const activate = std::get_if<core::Activate>(&intent);
        const bool accepts = activate != nullptr && !activate->typed;
        if (accepts || std::holds_alternative<core::Cancel>(intent)) {
            end(accepts);
            return core::Reply::handled().focus(m_tree->handle());
        }
        const core::Reply reply = LineEditor::onIntent(event);
        if (std::holds_alternative<core::FocusLost>(intent)) {
            end(true);
        }
        return reply;
    }

private:
    void end(bool accept) {
        if (!std::exchange(m_ended, true)) {
            m_tree->endRename(accept ? std::optional{text()} : std::nullopt);
        }
    }

    TreeView* m_tree;
    bool m_ended = false;
};

std::unique_ptr<TreeView> TreeView::create(core::UiContext& context,
                                           const render::TextShaper& shaper, TreeViewStyle style,
                                           SelectionMode mode) {
    COIL_EXPECTS(validStyle(style));
    return std::make_unique<TreeView>(ConstructionKey{}, context, shaper, style, mode);
}

TreeView::TreeView(ConstructionKey /*key*/, core::UiContext& context,
                   const render::TextShaper& shaper, TreeViewStyle style, SelectionMode mode)
    : Widget(context)
    , m_shaper{&shaper}
    , m_style{style}
    , m_selection{mode} {
    setFocusable(true);
}

Expected<void> TreeView::setItems(const std::vector<TreeItem>& roots) {
    std::vector<Flat> flat;
    for (const TreeItem& root : roots) {
        flatten(root, 0, std::nullopt, flat);
    }
    std::set<TreeItemId> ids;
    std::vector<Entry> entries;
    entries.reserve(flat.size());
    for (const Flat& each : flat) {
        COIL_EXPECTS(ids.insert(each.item->id).second); // ids are unique
        Expected<render::MeasuredText> text =
            render::measureText(*m_shaper, m_style.text.font, m_style.text.size, each.item->label);
        if (!text) {
            return std::unexpected{text.error()};
        }
        entries.push_back(Entry{.id = each.item->id,
                                .label = each.item->label,
                                .swatch = each.item->swatch,
                                .text = std::move(*text),
                                .depth = each.depth,
                                .parent = each.parent,
                                .end = each.end});
    }
    m_entries = std::move(entries);
    std::erase_if(m_expanded, [&ids](TreeItemId id) { return !ids.contains(id); });
    static_cast<void>(m_selection.prune([&ids](TreeItemId id) { return ids.contains(id); }));
    if (m_hovered && !ids.contains(*m_hovered)) {
        m_hovered.reset();
    }
    rebuildRows();
    invalidate();
    return {};
}

const TreeView::Entry& TreeView::entry(std::size_t index) const {
    return m_entries.at(index);
}

std::optional<std::size_t> TreeView::indexOf(TreeItemId id) const {
    const auto found = std::ranges::find(m_entries, id, &Entry::id);
    if (found == m_entries.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(std::distance(m_entries.begin(), found));
}

std::optional<std::size_t> TreeView::rowOf(std::size_t index) const {
    const auto found = std::ranges::find(m_rows, index);
    if (found == m_rows.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(std::distance(m_rows.begin(), found));
}

std::size_t TreeView::entryOfRow(std::size_t row) const {
    return m_rows.at(row);
}

void TreeView::setFilter(std::function<bool(const std::string&)> accepts) {
    m_filter = std::move(accepts);
    rebuildRows();
    invalidate();
}

bool TreeView::isOpen(std::size_t index) const {
    return m_filter ? m_unfiltered.contains(index) : m_expanded.contains(entry(index).id);
}

void TreeView::rebuildRows() {
    m_rows.clear();
    m_unfiltered.clear();
    if (m_filter) {
        // Backwards, what is in an item comes before it.
        for (std::size_t index = m_entries.size(); index-- > 0;) {
            const Entry& each = entry(index);
            if (!m_unfiltered.contains(index) && !m_filter(each.label)) {
                continue;
            }
            m_rows.push_back(index);
            if (each.parent) {
                m_unfiltered.insert(*each.parent);
            }
        }
        std::ranges::reverse(m_rows);
    }
    std::size_t index = m_filter ? m_entries.size() : 0;
    while (index < m_entries.size()) {
        m_rows.push_back(index);
        index = isOpen(index) ? index + 1 : entry(index).end;
    }
    if (m_hovered) {
        if (const std::optional<std::size_t> hovered = indexOf(*m_hovered);
            !hovered || !rowOf(*hovered)) {
            m_hovered.reset();
        }
    }
    clampScroll();
}

void TreeView::setExpanded(TreeItemId id, bool expanded) {
    if (!indexOf(id) || m_expanded.contains(id) == expanded) {
        return;
    }
    if (expanded) {
        m_expanded.insert(id);
    } else {
        m_expanded.erase(id);
    }
    rebuildRows();
    invalidate();
}

bool TreeView::isExpanded(TreeItemId id) const {
    return m_expanded.contains(id);
}

void TreeView::select(std::optional<TreeItemId> id) {
    const std::optional<std::size_t> index = id ? indexOf(*id) : std::nullopt;
    const std::optional<TreeItemId> chosen = index ? id : std::nullopt;
    if (index) {
        bool unfolded = false;
        for (std::optional<std::size_t> parent = entry(*index).parent; parent;
             parent = entry(*parent).parent) {
            unfolded = m_expanded.insert(entry(*parent).id).second || unfolded;
        }
        if (unfolded) {
            rebuildRows();
        }
    }
    if (m_selection.assign(chosen ? std::vector{*chosen} : std::vector<TreeItemId>{})) {
        invalidate();
    }
    if (index) {
        if (const std::optional<std::size_t> row = rowOf(*index)) {
            scrollIntoView(*row);
        }
    }
}

std::vector<TreeItemId> TreeView::visibleItems() const {
    std::vector<TreeItemId> ids;
    ids.reserve(m_rows.size());
    for (const std::size_t index : m_rows) {
        ids.push_back(entry(index).id);
    }
    return ids;
}

std::optional<std::size_t> TreeView::depthOf(TreeItemId id) const {
    const std::optional<std::size_t> index = indexOf(id);
    return index ? std::optional{entry(*index).depth} : std::nullopt;
}

foundation::Rect TreeView::rowRect(std::size_t row) const noexcept {
    const foundation::Rect area = contentBounds();
    return foundation::Rect{
        .origin = {.x = area.left(),
                   .y = area.top() + (static_cast<float>(row) * m_style.rowHeight) - m_scroll},
        .size = {.width = area.size.width, .height = m_style.rowHeight}};
}

float TreeView::levelLeft(std::size_t depth) const noexcept {
    return contentBounds().left() + m_style.padding + (static_cast<float>(depth) * m_style.indent);
}

std::optional<foundation::Rect> TreeView::rowBounds(TreeItemId id) const {
    const std::optional<std::size_t> index = indexOf(id);
    const std::optional<std::size_t> row = index ? rowOf(*index) : std::nullopt;
    return row ? std::optional{rowRect(*row)} : std::nullopt;
}

std::optional<foundation::Rect> TreeView::disclosureBounds(TreeItemId id) const {
    const std::optional<std::size_t> index = indexOf(id);
    const std::optional<std::size_t> row = index ? rowOf(*index) : std::nullopt;
    if (!row || m_filter || !entry(*index).hasChildren(*index)) {
        return std::nullopt;
    }
    const foundation::Rect rect = rowRect(*row);
    return foundation::Rect{.origin = {.x = levelLeft(entry(*index).depth), .y = rect.top()},
                            .size = {.width = m_style.indent, .height = rect.size.height}};
}

std::optional<std::size_t> TreeView::rowAt(foundation::Point position) const {
    const foundation::Rect area = contentBounds();
    if (!contains(area, position)) {
        return std::nullopt;
    }
    const float offset = position.y - area.top() + m_scroll;
    if (offset < 0.0F) {
        return std::nullopt;
    }
    const auto row = static_cast<std::size_t>(offset / m_style.rowHeight);
    return row < m_rows.size() ? std::optional{row} : std::nullopt;
}

void TreeView::clampScroll() {
    const float content = static_cast<float>(m_rows.size()) * m_style.rowHeight;
    const float most = std::max(0.0F, content - contentBounds().size.height);
    const float clamped = std::clamp(m_scroll, 0.0F, most);
    if (clamped != m_scroll) {
        m_scroll = clamped;
        invalidate();
    }
}

void TreeView::scrollIntoView(std::size_t row) {
    const float top = static_cast<float>(row) * m_style.rowHeight;
    const float view = contentBounds().size.height;
    float scroll = m_scroll;
    if (top < scroll) {
        scroll = top;
    } else if (top + m_style.rowHeight > scroll + view) {
        scroll = top + m_style.rowHeight - view;
    }
    if (scroll != m_scroll) {
        m_scroll = scroll;
        clampScroll();
        invalidate();
    }
}

void TreeView::setOnSelect(std::function<void(std::optional<TreeItemId>)> onSelect) {
    m_onSelect = std::move(onSelect);
}

void TreeView::setOnActivate(std::function<void(TreeItemId)> onActivate) {
    m_onActivate = std::move(onActivate);
}

void TreeView::setOnExpand(std::function<void(TreeItemId, bool)> onExpand) {
    m_onExpand = std::move(onExpand);
}

std::optional<TreeItemId> TreeView::selected() const {
    const std::optional<TreeItemId> current = m_selection.current();
    return current && m_selection.contains(*current) ? current : std::nullopt;
}

void TreeView::selectItems(std::vector<TreeItemId> ids) {
    std::erase_if(ids, [this](TreeItemId id) { return !indexOf(id); });
    if (m_selection.assign(std::move(ids))) {
        invalidate();
    }
}

void TreeView::changed(bool selectionChanged) {
    invalidate();
    if (selectionChanged && m_onSelect) {
        m_onSelect(selected());
    }
}

void TreeView::choose(std::optional<TreeItemId> id) {
    changed(m_selection.assign(id ? std::vector{*id} : std::vector<TreeItemId>{}));
}

void TreeView::extendTo(std::size_t row) {
    const std::optional<std::size_t> start =
        m_selection.anchor() ? indexOf(*m_selection.anchor()) : std::nullopt;
    const std::size_t anchor = start ? rowOf(*start).value_or(row) : row;
    std::vector<TreeItemId> range;
    range.reserve(std::max(anchor, row) - std::min(anchor, row) + 1);
    for (std::size_t each = std::min(anchor, row); each <= std::max(anchor, row); ++each) {
        range.push_back(entry(entryOfRow(each)).id);
    }
    changed(m_selection.extend(std::move(range), entry(entryOfRow(row)).id));
}

void TreeView::moveBy(std::ptrdiff_t by, bool extend) {
    if (m_rows.empty()) {
        return;
    }
    const std::optional<TreeItemId> current = m_selection.current();
    const std::optional<std::size_t> index = current ? indexOf(*current) : std::nullopt;
    const std::optional<std::size_t> row = index ? rowOf(*index) : std::nullopt;
    const auto last = static_cast<std::ptrdiff_t>(m_rows.size()) - 1;
    // With nothing current, the first step goes to the near end.
    std::ptrdiff_t to = by > 0 ? 0 : last;
    if (row) {
        to = std::clamp(static_cast<std::ptrdiff_t>(*row) + by, std::ptrdiff_t{0}, last);
    }
    const auto target = static_cast<std::size_t>(to);
    if (extend && m_selection.mode() == SelectionMode::Multiple) {
        extendTo(target);
    } else {
        choose(entry(entryOfRow(target)).id);
    }
    scrollIntoView(target);
}

void TreeView::toggle(std::size_t index, bool deep) {
    if (m_filter) {
        return;
    }
    const bool expand = !m_expanded.contains(entry(index).id);
    const std::size_t last = deep ? entry(index).end : index + 1;
    std::vector<TreeItemId> toggled;
    for (std::size_t each = index; each < last; ++each) {
        const Entry& item = entry(each);
        if (!item.hasChildren(each) || m_expanded.contains(item.id) == expand) {
            continue;
        }
        if (expand) {
            m_expanded.insert(item.id);
        } else {
            m_expanded.erase(item.id);
        }
        toggled.push_back(item.id);
    }
    rebuildRows();
    // A folded item hides its descendants: a selection among them moves up to it.
    std::vector<TreeItemId> shown = m_selection.ids();
    const std::size_t hidden = std::erase_if(shown, [this](TreeItemId id) {
        const std::optional<std::size_t> each = indexOf(id);
        return !each || !rowOf(*each);
    });
    if (hidden > 0) {
        shown.push_back(entry(index).id);
        changed(m_selection.assign(std::move(shown)));
    }
    invalidate();
    if (m_onExpand) {
        for (const TreeItemId id : toggled) {
            m_onExpand(id, expand);
        }
    }
}

void TreeView::setHovered(std::optional<TreeItemId> id) {
    if (id != m_hovered) {
        m_hovered = id;
        invalidate();
    }
}

core::Reply TreeView::onPress(const core::PointerDown& down) {
    if (!contains(contentBounds(), down.position)) {
        return core::Reply::unhandled();
    }
    const bool multiple = m_selection.mode() == SelectionMode::Multiple;
    const platform::KeyModifiers command = platform::commandModifier();
    const bool toggles = multiple && ((command.super && down.modifiers.super) ||
                                      (command.control && down.modifiers.control) ||
                                      down.modifiers.alt);
    const bool extends = multiple && down.modifiers.shift;
    m_pressed.reset();
    const std::optional<std::size_t> row = rowAt(down.position);
    if (!row) {
        if (!toggles && !extends) {
            choose(std::nullopt);
        }
        return core::Reply::handled();
    }
    const std::size_t index = entryOfRow(*row);
    const TreeItemId id = entry(index).id;
    if (const std::optional<foundation::Rect> arrow = disclosureBounds(id);
        arrow && contains(*arrow, down.position)) {
        toggle(index, down.modifiers.alt);
        return core::Reply::handled();
    }
    if (extends) {
        extendTo(*row);
    } else if (toggles) {
        changed(m_selection.toggle(id));
    } else if (m_selection.ids().size() > 1 && m_selection.contains(id)) {
        m_pressed = id; // It may be dragged, with the others.
    } else {
        choose(id);
        if (down.clicks == 2 && down.position.x >= labelLeft(entry(index))) {
            if (const std::optional<core::WidgetHandle> field = beginRename(id)) {
                return core::Reply::handled().focus(*field);
            }
        }
    }
    return core::Reply::handled();
}

core::Reply TreeView::onRelease(const core::PointerUp& up) {
    if (up.button != platform::PointerButton::Primary) {
        return core::Reply::unhandled();
    }
    if (const auto pressed = std::exchange(m_pressed, std::nullopt)) {
        const std::optional<std::size_t> row = rowAt(up.position);
        if (row && entry(entryOfRow(*row)).id == *pressed) {
            choose(pressed);
        }
    }
    return core::Reply::handled();
}

std::optional<core::DragPayload> TreeView::startDrag(foundation::Point position) {
    const std::optional<std::size_t> row = rowAt(position);
    if (!row || !m_dragging.start || !m_selection.contains(entry(entryOfRow(*row)).id)) {
        return std::nullopt;
    }
    m_pressed.reset();
    return m_dragging.start();
}

bool TreeView::dragOver(const core::DragEvent& event) {
    std::optional<Mark> mark;
    if (const std::optional<std::size_t> row = rowAt(event.position)) {
        const TreeItemId id = entry(entryOfRow(*row)).id;
        const foundation::Rect area = rowRect(*row);
        if (const std::optional<DropPlace> place =
                dropPlaceFor(m_dragging, event.payload, id,
                             (event.position.y - area.top()) / area.size.height)) {
            mark = Mark{.item = id, .place = *place};
        }
    } else if (contains(contentBounds(), event.position) && m_dragging.accepts &&
               m_dragging.accepts({.payload = event.payload, .item = {}, .place = DropPlace::On})) {
        mark = Mark{};
    }
    setMark(mark);
    return mark.has_value();
}

void TreeView::dragLeft() {
    setMark(std::nullopt);
}

void TreeView::takeDrop(const core::DragEvent& event) {
    const std::optional<Mark> mark = m_mark;
    setMark(std::nullopt);
    if (mark && m_dragging.onDrop) {
        m_dragging.onDrop({.payload = event.payload, .item = mark->item, .place = mark->place});
    }
}

void TreeView::setMark(std::optional<Mark> mark) {
    if (mark != m_mark) {
        m_mark = mark;
        invalidate();
    }
}

void TreeView::paintMark(render::Painter& painter, foundation::Rect row, float left,
                         DropPlace place) const {
    constexpr float kLine = 2.0F;
    if (place == DropPlace::On) {
        painter.strokeBorder(row, render::CornerRadii::all(2.0F), kLine, m_style.dropMark);
        return;
    }
    // From the item's own level on, so that it shows whose neighbour it would be.
    const float y = place == DropPlace::Before ? row.top() : row.bottom() - kLine;
    painter.fillRect(
        foundation::Rect{.origin = {.x = left, .y = y},
                         .size = {.width = std::max(row.right() - left, 0.0F), .height = kLine}},
        m_style.dropMark);
}

core::Reply TreeView::onEdit(core::EditAction action) {
    using core::EditAction;
    const auto all = static_cast<std::ptrdiff_t>(m_rows.size());
    const auto page =
        std::max(static_cast<std::ptrdiff_t>(contentBounds().size.height / m_style.rowHeight),
                 std::ptrdiff_t{1});
    switch (action) {
    case EditAction::SelectUp:
        moveBy(-1, true);
        break;
    case EditAction::SelectDown:
        moveBy(1, true);
        break;
    case EditAction::MovePageUp:
        moveBy(-page, false);
        break;
    case EditAction::MovePageDown:
        moveBy(page, false);
        break;
    case EditAction::MoveLineStart:
    case EditAction::SelectLineStart:
        moveBy(-all, action == EditAction::SelectLineStart);
        break;
    case EditAction::MoveLineEnd:
    case EditAction::SelectLineEnd:
        moveBy(all, action == EditAction::SelectLineEnd);
        break;
    case EditAction::SelectAll:
        if (m_selection.mode() != SelectionMode::Multiple || m_rows.empty()) {
            return core::Reply::unhandled();
        }
        changed(m_selection.extend(visibleItems(),
                                   m_selection.current().value_or(m_entries.front().id)));
        break;
    default:
        return core::Reply::unhandled();
    }
    return core::Reply::handled();
}

core::Reply TreeView::onNavigate(core::NavigationDirection direction) {
    using core::NavigationDirection;
    if (direction == NavigationDirection::Next || direction == NavigationDirection::Previous ||
        m_rows.empty()) {
        return core::Reply::unhandled();
    }
    if (direction == NavigationDirection::Up || direction == NavigationDirection::Down) {
        moveBy(direction == NavigationDirection::Up ? -1 : 1, false);
        return core::Reply::handled();
    }
    const std::optional<TreeItemId> current = m_selection.current();
    const std::optional<std::size_t> index = current ? indexOf(*current) : std::nullopt;
    const std::optional<std::size_t> row = index ? rowOf(*index) : std::nullopt;
    std::optional<std::size_t> target;
    if (!row) {
        target = 0;
    } else if (direction == NavigationDirection::Right) {
        const Entry& item = entry(*index);
        if (item.hasChildren(*index) && !isOpen(*index)) {
            toggle(*index, false);
        } else if (item.hasChildren(*index)) {
            target = *row + 1;
        }
    } else { // Left
        const Entry& item = entry(*index);
        if (item.hasChildren(*index) && !m_filter && isOpen(*index)) {
            toggle(*index, false);
        } else if (item.parent) {
            target = rowOf(*item.parent);
        }
    }
    if (target) {
        choose(entry(entryOfRow(*target)).id);
        scrollIntoView(*target);
    }
    return core::Reply::handled();
}

core::Reply TreeView::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        return down->button == platform::PointerButton::Primary ? onPress(*down)
                                                                : core::Reply::unhandled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent)) {
        return onRelease(*up);
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        const std::optional<std::size_t> row = rowAt(move->position);
        setHovered(row ? std::optional{entry(entryOfRow(*row)).id} : std::nullopt);
        return core::Reply::unhandled();
    }
    if (std::holds_alternative<core::PointerLeave>(intent)) {
        setHovered(std::nullopt);
        return core::Reply::unhandled();
    }
    if (const auto* scroll = std::get_if<core::Scroll>(&intent)) {
        const float before = m_scroll;
        m_scroll -= scroll->deltaY * m_style.scrollRows * m_style.rowHeight;
        clampScroll();
        if (m_scroll == before) {
            return core::Reply::unhandled(); // Nothing to scroll: an ancestor may.
        }
        invalidate();
        return core::Reply::handled();
    }
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        return onNavigate(navigate->direction);
    }
    if (const auto* edit = std::get_if<core::Edit>(&intent)) {
        return onEdit(edit->action);
    }
    if (std::holds_alternative<core::Activate>(intent)) {
        const std::optional<TreeItemId> item = selected();
        if (!item) {
            return core::Reply::unhandled();
        }
        if (m_onActivate) {
            m_onActivate(*item);
        }
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusGained>(intent) ||
        std::holds_alternative<core::FocusLost>(intent)) {
        m_focused = std::holds_alternative<core::FocusGained>(intent);
        invalidate();
        return core::Reply::handled();
    }
    return core::Reply::unhandled();
}

foundation::Size TreeView::measureContent(const layout::BoxConstraints& constraints) {
    float widest = 0.0F;
    for (const std::size_t index : m_rows) {
        const Entry& item = entry(index);
        const float swatch = item.swatch ? m_style.swatchSize + m_style.padding : 0.0F;
        widest = std::max(widest, m_style.padding +
                                      (static_cast<float>(item.depth + 1) * m_style.indent) +
                                      swatch + item.text.size.width + m_style.padding);
    }
    return constraints.constrain(foundation::Size{
        .width = widest, .height = static_cast<float>(m_rows.size()) * m_style.rowHeight});
}

void TreeView::arrangeContent(foundation::Rect contentBounds) {
    static_cast<void>(contentBounds);
    clampScroll();
    arrangeNameField();
}

float TreeView::labelLeft(const Entry& item) const noexcept {
    return levelLeft(item.depth) + m_style.indent +
           (item.swatch ? m_style.swatchSize + m_style.padding : 0.0F);
}

void TreeView::setRename(std::function<void(TreeItemId, const std::string&)> onRename,
                         platform::Clipboard* clipboard) {
    m_onRename = std::move(onRename);
    m_clipboard = clipboard;
}

std::optional<core::WidgetHandle> TreeView::beginRename(TreeItemId id) {
    const std::optional<std::size_t> index = indexOf(id);
    const std::optional<std::size_t> row = index ? rowOf(*index) : std::nullopt;
    if (!row || !m_onRename || m_nameField != nullptr) {
        return std::nullopt;
    }
    auto field = std::make_unique<NameField>(*this);
    if (!field->show(entry(*index).label)) {
        return std::nullopt;
    }
    scrollIntoView(*row);
    m_nameField = &addChild(std::move(field));
    m_renaming = id;
    return m_nameField->handle();
}

void TreeView::endRename(const std::optional<std::string>& name) {
    const std::optional<TreeItemId> id = std::exchange(m_renaming, std::nullopt);
    const std::optional<std::size_t> index = id ? indexOf(*id) : std::nullopt;
    invalidate(); // The field goes in the next layout, outside event handling.
    if (index && name && !name->empty() && *name != entry(*index).label) {
        m_onRename(*id, *name);
    }
}

void TreeView::arrangeNameField() {
    if (m_nameField == nullptr) {
        return;
    }
    const std::optional<std::size_t> index = m_renaming ? indexOf(*m_renaming) : std::nullopt;
    const std::optional<std::size_t> row = index ? rowOf(*index) : std::nullopt;
    if (!row) { // The edit ended, or its item is gone or folded away.
        m_renaming.reset();
        removeChild(*std::exchange(m_nameField, nullptr));
        return;
    }
    const foundation::Rect rect = rowRect(*row);
    const float left = labelLeft(entry(*index)) - m_style.rename.padding.left;
    const foundation::Size size{.width = std::max(rect.right() - left, 0.0F),
                                .height = rect.size.height};
    static_cast<void>(m_nameField->measure(
        layout::BoxConstraints::tight(size).value_or(layout::BoxConstraints{})));
    m_nameField->arrange({.origin = {.x = left, .y = rect.top()}, .size = size});
}

void TreeView::paintRow(render::Painter& painter, std::size_t row) const {
    const std::size_t index = entryOfRow(row);
    const Entry& item = entry(index);
    const foundation::Rect rect = rowRect(row);
    if (m_selection.contains(item.id)) {
        painter.fillRect(rect, m_focused ? m_style.focusedSelectedRow : m_style.selectedRow);
    } else if (m_hovered == item.id) {
        painter.fillRect(rect, m_style.hoveredRow);
    }
    // Guides: one line per ancestor level, through the middle of that level's arrow room.
    for (std::size_t level = 0; level < item.depth; ++level) {
        const float x = std::floor(levelLeft(level) + (m_style.indent / 2.0F));
        painter.fillRect(foundation::Rect{.origin = {.x = x, .y = rect.top()},
                                          .size = {.width = 1.0F, .height = rect.size.height}},
                         m_style.guide);
    }
    const float left = levelLeft(item.depth);
    const float middle = rect.top() + (rect.size.height / 2.0F);
    if (item.hasChildren(index) && (!m_filter || isOpen(index))) {
        const float cx = left + (m_style.indent / 2.0F);
        const float half = m_style.disclosureSize / 2.0F;
        render::Path arrow;
        if (isOpen(index)) { // Pointing down.
            arrow.moveTo({.x = cx - half, .y = middle - (half / 2.0F)})
                .lineTo({.x = cx + half, .y = middle - (half / 2.0F)})
                .lineTo({.x = cx, .y = middle + (half / 2.0F) + 1.0F})
                .close();
        } else { // Pointing right.
            arrow.moveTo({.x = cx - (half / 2.0F), .y = middle - half})
                .lineTo({.x = cx + (half / 2.0F) + 1.0F, .y = middle})
                .lineTo({.x = cx - (half / 2.0F), .y = middle + half})
                .close();
        }
        painter.fillPath(arrow, m_style.disclosure);
    }
    float x = left + m_style.indent;
    if (item.swatch) {
        painter.fillRoundedRect(
            foundation::Rect{.origin = {.x = x, .y = middle - (m_style.swatchSize / 2.0F)},
                             .size = {.width = m_style.swatchSize, .height = m_style.swatchSize}},
            render::CornerRadii::all(2.0F), *item.swatch);
        x += m_style.swatchSize + m_style.padding;
    }
    const float top = rect.top() + ((rect.size.height - item.text.size.height) / 2.0F);
    painter.drawGlyphRun(foundation::Point{.x = x, .y = top + item.text.baseline}, item.text.run,
                         m_style.text.color);
    if (m_mark && m_mark->item == item.id) {
        paintMark(painter, rect, left, m_mark->place);
    }
}

void TreeView::paint(render::Painter& painter) const {
    const foundation::Rect area = contentBounds();
    if (m_style.background.a > 0.0F) {
        painter.fillRect(bounds(), m_style.background);
    }
    if (m_rows.empty() || area.size.height <= 0.0F) {
        return;
    }
    const auto first = static_cast<std::size_t>(m_scroll / m_style.rowHeight);
    const auto last = std::min(
        m_rows.size(),
        static_cast<std::size_t>(std::ceil((m_scroll + area.size.height) / m_style.rowHeight)));
    painter.pushClip(area);
    for (std::size_t row = first; row < last; ++row) {
        paintRow(painter, row);
    }
    painter.popClip();
}

core::AutomationInfo TreeView::automationInfo() const {
    const std::optional<TreeItemId> item = selected();
    const std::optional<std::size_t> index = item ? indexOf(*item) : std::nullopt;
    return core::AutomationInfo{.role = core::AutomationRole::Tree,
                                .name = index ? entry(*index).label : std::string{},
                                .state = core::AutomationState{.focused = m_focused},
                                .actions = {}};
}

std::vector<core::AutomationPart> TreeView::automationParts() const {
    return partsUnder(std::nullopt);
}

std::vector<core::AutomationPart> TreeView::partsUnder(std::optional<std::size_t> parent) const {
    std::vector<core::AutomationPart> parts;
    const foundation::Rect area = contentBounds();
    const std::size_t end = parent ? entry(*parent).end : m_entries.size();
    for (std::size_t index = parent ? *parent + 1 : 0; index < end; index = entry(index).end) {
        const Entry& item = entry(index);
        const std::optional<std::size_t> row = rowOf(index);
        if (!row) {
            continue;
        }
        const foundation::Rect rect = rowRect(*row);
        const bool hidden = rect.bottom() <= area.top() || rect.top() >= area.bottom();
        const bool open = item.hasChildren(index) && isOpen(index);
        core::AutomationPart part{.segment = std::format("item#{}", item.id.value),
                                  .info = {.role = core::AutomationRole::TreeItem,
                                           .name = item.label,
                                           .state = {.selected = m_selection.contains(item.id),
                                                     .expanded = open,
                                                     .hidden = hidden},
                                           .actions = {"press"}},
                                  .bounds = rect,
                                  .children = {}};
        if (const std::optional<foundation::Rect> arrow = disclosureBounds(item.id)) {
            part.children.push_back(
                core::AutomationPart{.segment = "disclosure",
                                     .info = {.role = core::AutomationRole::Button,
                                              .name = open ? "Fold" : "Unfold",
                                              .state = {.expanded = open, .hidden = hidden},
                                              .actions = {"press"}},
                                     .bounds = *arrow,
                                     .children = {}});
        }
        if (open) {
            std::vector<core::AutomationPart> inside = partsUnder(index);
            part.children.insert(part.children.end(), std::make_move_iterator(inside.begin()),
                                 std::make_move_iterator(inside.end()));
        }
        parts.push_back(std::move(part));
    }
    return parts;
}

} // namespace coil::widgets
