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
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/tree_view.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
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

} // namespace

std::unique_ptr<TreeView> TreeView::create(core::UiContext& context,
                                           const render::TextShaper& shaper, TreeViewStyle style) {
    COIL_EXPECTS(validStyle(style));
    return std::make_unique<TreeView>(ConstructionKey{}, context, shaper, style);
}

TreeView::TreeView(ConstructionKey /*key*/, core::UiContext& context,
                   const render::TextShaper& shaper, TreeViewStyle style)
    : Widget(context)
    , m_shaper{&shaper}
    , m_style{style} {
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
    if (m_selected && !ids.contains(*m_selected)) {
        m_selected.reset();
    }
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

void TreeView::rebuildRows() {
    m_rows.clear();
    std::size_t index = 0;
    while (index < m_entries.size()) {
        m_rows.push_back(index);
        const Entry& each = entry(index);
        index = m_expanded.contains(each.id) ? index + 1 : each.end;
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
    if (chosen != m_selected) {
        m_selected = chosen;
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
    if (!row || !entry(*index).hasChildren(*index)) {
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

void TreeView::choose(std::optional<TreeItemId> id) {
    if (id == m_selected) {
        return;
    }
    m_selected = id;
    invalidate();
    if (m_onSelect) {
        m_onSelect(id);
    }
}

void TreeView::toggle(std::size_t index, bool deep) {
    const bool expand = !m_expanded.contains(entry(index).id);
    const std::size_t last = deep ? entry(index).end : index + 1;
    std::vector<TreeItemId> changed;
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
        changed.push_back(item.id);
    }
    rebuildRows();
    // A folded item hides its descendants: a selection among them moves up to it.
    if (const std::optional<std::size_t> selected =
            m_selected ? indexOf(*m_selected) : std::nullopt;
        selected && !rowOf(*selected)) {
        choose(entry(index).id);
    }
    invalidate();
    if (m_onExpand) {
        for (const TreeItemId id : changed) {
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

core::Reply TreeView::onPress(foundation::Point position, bool alt) {
    if (!contains(contentBounds(), position)) {
        return core::Reply::unhandled();
    }
    const std::optional<std::size_t> row = rowAt(position);
    if (!row) {
        choose(std::nullopt);
        return core::Reply::handled();
    }
    const std::size_t index = entryOfRow(*row);
    if (const std::optional<foundation::Rect> arrow = disclosureBounds(entry(index).id);
        arrow && contains(*arrow, position)) {
        toggle(index, alt);
        return core::Reply::handled();
    }
    choose(entry(index).id);
    return core::Reply::handled();
}

core::Reply TreeView::onNavigate(core::NavigationDirection direction) {
    using core::NavigationDirection;
    if (direction == NavigationDirection::Next || direction == NavigationDirection::Previous ||
        m_rows.empty()) {
        return core::Reply::unhandled();
    }
    const std::optional<std::size_t> index = m_selected ? indexOf(*m_selected) : std::nullopt;
    const std::optional<std::size_t> row = index ? rowOf(*index) : std::nullopt;
    std::optional<std::size_t> target;
    if (direction == NavigationDirection::Up) {
        target = row ? std::max<std::size_t>(*row, 1) - 1 : m_rows.size() - 1;
    } else if (direction == NavigationDirection::Down) {
        target = !row ? 0 : std::min(*row + 1, m_rows.size() - 1);
    } else if (!row) {
        target = 0;
    } else if (direction == NavigationDirection::Right) {
        const Entry& item = entry(*index);
        if (item.hasChildren(*index) && !m_expanded.contains(item.id)) {
            toggle(*index, false);
        } else if (item.hasChildren(*index)) {
            target = *row + 1;
        }
    } else { // Left
        const Entry& item = entry(*index);
        if (item.hasChildren(*index) && m_expanded.contains(item.id)) {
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
        if (down->button != platform::PointerButton::Primary) {
            return core::Reply::unhandled();
        }
        return onPress(down->position, down->modifiers.alt);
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
    if (std::holds_alternative<core::Activate>(intent)) {
        if (!m_selected) {
            return core::Reply::unhandled();
        }
        if (m_onActivate) {
            m_onActivate(*m_selected);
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
    Widget::arrangeContent(contentBounds);
    clampScroll();
}

void TreeView::paintRow(render::Painter& painter, std::size_t row) const {
    const std::size_t index = entryOfRow(row);
    const Entry& item = entry(index);
    const foundation::Rect rect = rowRect(row);
    if (m_selected == item.id) {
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
    if (item.hasChildren(index)) {
        const float cx = left + (m_style.indent / 2.0F);
        const float half = m_style.disclosureSize / 2.0F;
        render::Path arrow;
        if (m_expanded.contains(item.id)) { // Pointing down.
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
    const std::optional<std::size_t> index = m_selected ? indexOf(*m_selected) : std::nullopt;
    return core::AutomationInfo{.role = core::AutomationRole::Tree,
                                .name = index ? entry(*index).label : std::string{},
                                .state = core::AutomationState{.focused = m_focused},
                                .actions = {}};
}

} // namespace coil::widgets
