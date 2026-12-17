#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/widgets/item_drag.hpp>
#include <coil/widgets/item_selection.hpp>
#include <coil/widgets/item_view.hpp>
#include <coil/widgets/scroll_view.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

using foundation::Point;
using foundation::Rect;
using foundation::Size;
using layout::BoxConstraints;

bool isPositive(float value) {
    return std::isfinite(value) && value > 0.0F;
}

bool contains(Rect rect, Point point) {
    return point.x >= rect.left() && point.y >= rect.top() &&
           point.x < rect.left() + rect.size.width && point.y < rect.top() + rect.size.height;
}

BoxConstraints tightly(Size size) {
    return BoxConstraints::tight(size).value_or(BoxConstraints{});
}

std::size_t countOf(const ItemSource& source) {
    COIL_EXPECTS(source.count);
    return source.count();
}

/// Holds the items in view. The view places them; it only cuts them off.
class Clip final : public core::Widget {
public:
    explicit Clip(core::UiContext& context)
        : Widget(context) {}

protected:
    void arrangeContent(Rect /*contentBounds*/) override {}

    [[nodiscard]] bool hitTest(Point /*position*/) const override { return false; }
};

} // namespace

std::size_t ItemGrid::rows() const {
    return (count + columns - 1) / columns;
}

double ItemGrid::height() const {
    const double pitch = static_cast<double>(cell.height) + gap;
    return count == 0 ? 0.0 : (static_cast<double>(rows()) * pitch) - gap;
}

double ItemGrid::top(std::size_t index) const {
    const std::size_t row = index / columns;
    return static_cast<double>(row) * (static_cast<double>(cell.height) + gap);
}

float ItemGrid::left(std::size_t index) const {
    return static_cast<float>(index % columns) * (cell.width + gap);
}

std::pair<std::size_t, std::size_t> ItemGrid::visible(double offset, double height) const {
    if (count == 0 || height <= 0.0) {
        return {0, 0};
    }
    const double pitch = static_cast<double>(cell.height) + gap;
    const auto first = static_cast<std::size_t>(std::max(offset, 0.0) / pitch) * columns;
    const auto last = static_cast<std::size_t>(std::ceil((offset + height) / pitch)) * columns;
    return {std::min(first, count), std::min(last, count)};
}

std::optional<std::size_t> ItemGrid::at(float x, double y) const {
    if (x < 0.0F || y < 0.0) {
        return std::nullopt;
    }
    const auto column = static_cast<std::size_t>(x / (cell.width + gap));
    const auto row = static_cast<std::size_t>(y / (static_cast<double>(cell.height) + gap));
    const std::size_t index = (row * columns) + column;
    const bool inside = column < columns && index < count && x < left(index) + cell.width &&
                        y < top(index) + cell.height;
    return inside ? std::optional{index} : std::nullopt;
}

/// The place of one item in view: draws what is behind the item's widget, its only child.
class ItemView::Slot final : public core::Widget {
public:
    Slot(const ItemView& view, std::size_t index)
        : Widget(view.context())
        , m_view{&view}
        , m_index{index} {
        if (std::unique_ptr<core::Widget> made = view.m_source.make(index)) {
            addChild(std::move(made));
        }
    }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override {
        const bool enter = std::holds_alternative<core::PointerEnter>(event.intent());
        if (enter || std::holds_alternative<core::PointerLeave>(event.intent())) {
            m_hovered = enter;
            invalidate();
        }
        return core::Reply::unhandled();
    }

protected:
    void paint(render::Painter& painter) const override {
        const render::Color fill = m_view->fillOf(m_index, m_hovered);
        if (fill.a > 0.0F) {
            painter.fillRoundedRect(bounds(),
                                    render::CornerRadii::all(m_view->m_style.cornerRadius), fill);
        }
        if (m_view->m_mark && m_view->m_mark->item == m_view->idOf(m_index)) {
            paintMark(painter, m_view->m_mark->place);
        }
    }

    [[nodiscard]] core::AutomationInfo automationInfo() const override {
        return core::AutomationInfo{
            .role = core::AutomationRole::ListItem,
            .name = m_view->m_source.name ? m_view->m_source.name(m_index) : std::string{},
            .state = {.selected = m_view->m_selection.contains(m_view->idOf(m_index))},
            .actions = {}};
    }

private:
    void paintMark(render::Painter& painter, DropPlace place) const {
        constexpr float kLine = 2.0F;
        const render::Color color = m_view->m_style.dropMark;
        Rect line = bounds();
        if (place == DropPlace::On) {
            painter.strokeBorder(line, render::CornerRadii::all(m_view->m_style.cornerRadius),
                                 kLine, color);
            return;
        }
        // Along the edge towards the neighbour: above and below rows, beside tiles.
        const bool rows = m_view->m_grid.columns == 1;
        float& length = rows ? line.size.height : line.size.width;
        float& start = rows ? line.origin.y : line.origin.x;
        if (place == DropPlace::After) {
            start += length - kLine;
        }
        length = kLine;
        painter.fillRect(line, color);
    }

    const ItemView* m_view;
    std::size_t m_index;
    bool m_hovered = false;
};

ItemView::ItemView(core::UiContext& context, ItemSource source, SelectionMode mode,
                   ItemViewStyle style)
    : Widget(context)
    , m_source{std::move(source)}
    , m_style{style}
    , m_selection{mode}
    , m_count{countOf(m_source)}
    , m_clip{&addChild(std::make_unique<Clip>(context))}
    , m_bar{&addChild(std::make_unique<ScrollBar>(context, layout::Axis::Vertical, style.bar))} {
    COIL_EXPECTS(m_source.make);
    m_bar->setOnScroll([this](float offset) { setOffset(offset); });
    setFocusable(true);
}

ItemId ItemView::idOf(std::size_t index) const {
    return m_source.id ? m_source.id(index) : ItemId{.value = index};
}

std::optional<std::size_t> ItemView::indexOf(std::optional<ItemId> id) const {
    if (!id) {
        return std::nullopt;
    }
    if (!m_source.id) {
        return id->value < m_count ? std::optional<std::size_t>{id->value} : std::nullopt;
    }
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_source.id(index) == *id) {
            return index;
        }
    }
    return std::nullopt;
}

std::vector<ItemId> ItemView::idsBetween(std::size_t first, std::size_t last) const {
    std::vector<ItemId> ids;
    ids.reserve(last - first + 1);
    for (std::size_t index = first; index <= last; ++index) {
        ids.push_back(idOf(index));
    }
    return ids;
}

std::vector<ItemId> ItemView::existing(std::vector<ItemId> wanted) const {
    std::ranges::sort(wanted);
    std::vector<ItemId> found;
    for (std::size_t index = 0; index < m_count && !wanted.empty(); ++index) {
        if (const ItemId id = idOf(index); std::ranges::binary_search(wanted, id)) {
            found.push_back(id);
        }
    }
    std::ranges::sort(found);
    return found;
}

void ItemView::refresh() {
    m_count = m_source.count();
    keepSlots(0, 0);
    std::vector<ItemId> wanted = m_selection.ids();
    for (const std::optional<ItemId> id : {m_selection.current(), m_selection.anchor()}) {
        if (id) {
            wanted.push_back(*id);
        }
    }
    const std::vector<ItemId> found = existing(std::move(wanted));
    static_cast<void>(
        m_selection.prune([&found](ItemId id) { return std::ranges::binary_search(found, id); }));
    if (m_reveal && *m_reveal >= m_count) {
        m_reveal.reset();
    }
    invalidate();
}

void ItemView::select(std::vector<ItemId> ids) {
    const std::vector<ItemId> found = existing(ids);
    std::erase_if(ids, [&found](ItemId id) { return !std::ranges::binary_search(found, id); });
    if (m_selection.assign(std::move(ids))) {
        invalidate();
    }
}

double ItemView::maxOffset() const {
    return std::max(m_grid.height() - m_clip->bounds().size.height, 0.0);
}

void ItemView::setOffset(double offset) {
    const double to = std::clamp(offset, 0.0, maxOffset());
    if (to != m_offset) {
        m_offset = to;
        invalidate();
    }
}

void ItemView::reveal(std::size_t index) {
    const double top = m_grid.top(index);
    const double height = m_grid.cell.height;
    const double view = m_clip->bounds().size.height;
    if (top < m_offset || height > view) {
        setOffset(top);
    } else if (top + height > m_offset + view) {
        setOffset(top + height - view);
    }
}

void ItemView::scrollTo(std::size_t index) {
    COIL_EXPECTS(index < m_count);
    m_reveal = index;
    invalidate();
}

Rect ItemView::itemBounds(std::size_t index) const {
    const Rect view = m_clip->bounds();
    return Rect{.origin = {.x = view.left() + m_grid.left(index),
                           .y = view.top() + static_cast<float>(m_grid.top(index) - m_offset)},
                .size = m_grid.cell};
}

std::optional<std::size_t> ItemView::itemAt(Point position) const {
    const Rect view = m_clip->bounds();
    if (!contains(view, position)) {
        return std::nullopt;
    }
    return m_grid.at(position.x - view.left(), position.y - view.top() + m_offset);
}

core::Widget* ItemView::widgetOf(std::size_t index) const {
    if (index < m_first || index >= m_first + m_slots.size()) {
        return nullptr;
    }
    const Slot& slot = *m_slots.at(index - m_first);
    return slot.childCount() > 0 ? &slot.childAt(0) : nullptr;
}

render::Color ItemView::fillOf(std::size_t index, bool hovered) const {
    if (m_selection.contains(idOf(index))) {
        return m_focused ? m_style.focusedSelected : m_style.selected;
    }
    if (hovered) {
        return m_style.hovered;
    }
    return (index / m_grid.columns) % 2 == 1 ? m_style.stripe : render::Color{.a = 0.0F};
}

void ItemView::keepSlots(std::size_t first, std::size_t last) {
    std::vector<Slot*> kept;
    kept.reserve(last - first);
    const std::size_t oldLast = m_first + m_slots.size();
    for (std::size_t index = first; index < last; ++index) {
        kept.push_back(index >= m_first && index < oldLast ? m_slots.at(index - m_first) : nullptr);
    }
    for (std::size_t index = m_first; index < oldLast; ++index) {
        if (index < first || index >= last) {
            m_clip->removeChild(*m_slots.at(index - m_first));
        }
    }
    for (std::size_t place = 0; place < kept.size(); ++place) {
        if (kept.at(place) == nullptr) {
            kept.at(place) =
                &m_clip->insertChild(place, std::make_unique<Slot>(*this, first + place));
        }
    }
    m_slots = std::move(kept);
    m_first = first;
}

Size ItemView::measureContent(const BoxConstraints& constraints) {
    const float width = std::isfinite(constraints.maxWidth()) ? constraints.maxWidth() : 0.0F;
    const ItemGrid grid = gridFor(m_count, width);
    return constraints.constrain(Size{.width = width, .height = static_cast<float>(grid.height())});
}

void ItemView::arrangeContent(Rect contentBounds) {
    const Size size = contentBounds.size;
    Size view = size;
    m_grid = gridFor(m_count, view.width);
    if (m_grid.height() > view.height) {
        view.width = std::max(view.width - m_style.bar.thickness, 0.0F);
        m_grid = gridFor(m_count, view.width);
    }
    m_clip->arrange(Rect{.origin = contentBounds.origin, .size = view});
    m_offset = std::clamp(m_offset, 0.0, maxOffset());
    if (const std::optional<std::size_t> index = std::exchange(m_reveal, std::nullopt)) {
        reveal(*index);
    }
    m_bar->setRange(static_cast<float>(m_grid.height()), view.height, static_cast<float>(m_offset));
    const Rect bar{.origin = {.x = contentBounds.left() + view.width, .y = contentBounds.top()},
                   .size = {.width = size.width - view.width, .height = view.height}};
    static_cast<void>(m_bar->measure(tightly(bar.size)));
    m_bar->arrange(bar);
    const auto [first, last] = m_grid.visible(m_offset, view.height);
    keepSlots(first, last);
    for (std::size_t index = first; index < last; ++index) {
        Slot& slot = *m_slots.at(index - first);
        static_cast<void>(slot.measure(tightly(m_grid.cell)));
        slot.arrange(itemBounds(index));
    }
}

void ItemView::paint(render::Painter& painter) const {
    if (m_style.background.a > 0.0F) {
        painter.fillRect(contentBounds(), m_style.background);
    }
}

void ItemView::changed(bool selectionChanged) {
    invalidate();
    if (selectionChanged && m_onSelect) {
        m_onSelect();
    }
}

bool ItemView::extendTo(std::size_t index) {
    const std::size_t anchor = indexOf(m_selection.anchor()).value_or(index);
    return m_selection.extend(idsBetween(std::min(anchor, index), std::max(anchor, index)),
                              idOf(index));
}

void ItemView::moveTo(std::size_t index, bool extend) {
    reveal(index);
    changed(extend && m_selection.mode() == SelectionMode::Multiple
                ? extendTo(index)
                : m_selection.assign({idOf(index)}));
}

void ItemView::moveBy(std::ptrdiff_t by, bool extend) {
    if (m_count == 0) {
        return;
    }
    const auto last = static_cast<std::ptrdiff_t>(m_count) - 1;
    const std::optional<std::size_t> current = indexOf(m_selection.current());
    // With nothing current, the first step goes to the near end.
    std::ptrdiff_t to = by > 0 ? 0 : last;
    if (current) {
        to = static_cast<std::ptrdiff_t>(*current) + by;
    }
    moveTo(static_cast<std::size_t>(std::clamp(to, std::ptrdiff_t{0}, last)), extend);
}

core::Reply ItemView::onPress(const core::PointerDown& down) {
    const std::optional<std::size_t> index = itemAt(down.position);
    const bool primary = down.button == platform::PointerButton::Primary;
    if (!primary) {
        if (down.button == platform::PointerButton::Secondary && index &&
            !m_selection.contains(idOf(*index))) {
            changed(m_selection.assign({idOf(*index)}));
        }
        return core::Reply::unhandled();
    }
    const bool multiple = m_selection.mode() == SelectionMode::Multiple;
    const platform::KeyModifiers command = platform::commandModifier();
    const bool toggles = multiple && ((command.super && down.modifiers.super) ||
                                      (command.control && down.modifiers.control));
    const bool extends = multiple && down.modifiers.shift;
    m_pressed.reset();
    if (!index) {
        changed(!toggles && !extends && m_selection.clear());
    } else if (extends) {
        changed(extendTo(*index));
    } else if (toggles) {
        changed(m_selection.toggle(idOf(*index)));
    } else if (m_selection.ids().size() > 1 && m_selection.contains(idOf(*index))) {
        m_pressed = index; // It may be dragged, with the others.
    } else {
        changed(m_selection.assign({idOf(*index)}));
        if (down.clicks == 2 && m_onActivate) {
            m_onActivate(*index);
        }
    }
    return core::Reply::handled();
}

core::Reply ItemView::onRelease(const core::PointerUp& up) {
    if (up.button != platform::PointerButton::Primary) {
        return core::Reply::unhandled();
    }
    if (const auto pressed = std::exchange(m_pressed, std::nullopt);
        pressed && itemAt(up.position) == pressed) {
        changed(m_selection.assign({idOf(*pressed)}));
    }
    return core::Reply::handled();
}

std::optional<core::DragPayload> ItemView::startDrag(Point position) {
    const std::optional<std::size_t> index = itemAt(position);
    if (!index || !m_dragging.start || !m_selection.contains(idOf(*index))) {
        return std::nullopt;
    }
    m_pressed.reset();
    return m_dragging.start();
}

bool ItemView::dragOver(const core::DragEvent& event) {
    std::optional<Mark> mark;
    if (const std::optional<std::size_t> index = itemAt(event.position)) {
        const Rect area = itemBounds(*index);
        const float fraction = m_grid.columns == 1
                                   ? (event.position.y - area.top()) / area.size.height
                                   : (event.position.x - area.left()) / area.size.width;
        if (const std::optional<DropPlace> place =
                dropPlaceFor(m_dragging, event.payload, idOf(*index), fraction)) {
            mark = Mark{.item = idOf(*index), .place = *place};
        }
    } else if (m_dragging.accepts &&
               m_dragging.accepts({.payload = event.payload, .item = {}, .place = DropPlace::On})) {
        mark = Mark{};
    }
    setMark(mark);
    return mark.has_value();
}

void ItemView::dragLeft() {
    setMark(std::nullopt);
}

void ItemView::takeDrop(const core::DragEvent& event) {
    const std::optional<Mark> mark = m_mark;
    setMark(std::nullopt);
    if (mark && m_dragging.onDrop) {
        m_dragging.onDrop({.payload = event.payload, .item = mark->item, .place = mark->place});
    }
}

void ItemView::setMark(std::optional<Mark> mark) {
    if (mark != m_mark) {
        m_mark = mark;
        invalidate();
    }
}

core::Reply ItemView::onNavigate(core::NavigationDirection direction) {
    using core::NavigationDirection;
    const auto row = static_cast<std::ptrdiff_t>(m_grid.columns);
    switch (direction) {
    case NavigationDirection::Up:
        moveBy(-row, false);
        return core::Reply::handled();
    case NavigationDirection::Down:
        moveBy(row, false);
        return core::Reply::handled();
    case NavigationDirection::Left:
    case NavigationDirection::Right:
        if (row == 1) {
            return core::Reply::unhandled();
        }
        moveBy(direction == NavigationDirection::Left ? -1 : 1, false);
        return core::Reply::handled();
    case NavigationDirection::Next:
    case NavigationDirection::Previous:
        break;
    }
    return core::Reply::unhandled();
}

std::ptrdiff_t ItemView::rowsPerPage() const {
    const double pitch = static_cast<double>(m_grid.cell.height) + m_grid.gap;
    if (pitch <= 0.0) {
        return 1; // Not laid out yet.
    }
    return std::max(static_cast<std::ptrdiff_t>(m_clip->bounds().size.height / pitch),
                    std::ptrdiff_t{1});
}

core::Reply ItemView::onEdit(core::EditAction action) {
    using core::EditAction;
    const auto row = static_cast<std::ptrdiff_t>(m_grid.columns);
    const auto all = static_cast<std::ptrdiff_t>(m_count);
    const std::ptrdiff_t page = rowsPerPage() * row;
    switch (action) {
    case EditAction::SelectUp:
        moveBy(-row, true);
        break;
    case EditAction::SelectDown:
        moveBy(row, true);
        break;
    case EditAction::SelectLeft:
        moveBy(-1, true);
        break;
    case EditAction::SelectRight:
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
        if (m_selection.mode() != SelectionMode::Multiple) {
            return core::Reply::unhandled();
        }
        if (m_count > 0) {
            changed(m_selection.extend(idsBetween(0, m_count - 1),
                                       m_selection.current().value_or(idOf(0))));
        }
        break;
    default:
        return core::Reply::unhandled();
    }
    return core::Reply::handled();
}

core::Reply ItemView::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        return onPress(*down);
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent)) {
        return onRelease(*up);
    }
    if (const auto* scroll = std::get_if<core::Scroll>(&intent)) {
        const double before = m_offset;
        setOffset(m_offset - (static_cast<double>(scroll->deltaY) * m_style.step));
        return m_offset != before ? core::Reply::handled() : core::Reply::unhandled();
    }
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        return onNavigate(navigate->direction);
    }
    if (const auto* edit = std::get_if<core::Edit>(&intent)) {
        return onEdit(edit->action);
    }
    if (std::holds_alternative<core::Activate>(intent)) {
        const std::optional<std::size_t> current = indexOf(m_selection.current());
        if (!current || !m_onActivate) {
            return core::Reply::unhandled();
        }
        m_onActivate(*current);
        return core::Reply::handled();
    }
    if (const auto* open = std::get_if<core::OpenContextMenu>(&intent);
        open != nullptr && m_onContextMenu) {
        m_onContextMenu(open->position);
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

core::AutomationInfo ItemView::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::List,
                                .value = static_cast<double>(m_count),
                                .state = {.focused = m_focused},
                                .actions = {}};
}

ListView::ListView(core::UiContext& context, ItemSource source, float rowHeight, SelectionMode mode,
                   ItemViewStyle style)
    : ItemView(context, std::move(source), mode, style)
    , m_rowHeight{rowHeight} {
    COIL_EXPECTS(isPositive(rowHeight));
}

ItemGrid ListView::gridFor(std::size_t count, float width) const {
    return ItemGrid{
        .count = count, .columns = 1, .cell = {.width = width, .height = m_rowHeight}, .gap = 0.0F};
}

TileView::TileView(core::UiContext& context, ItemSource source, Size tile, float gap,
                   SelectionMode mode, ItemViewStyle style)
    : ItemView(context, std::move(source), mode, style)
    , m_tile{tile}
    , m_gap{gap} {
    COIL_EXPECTS(isPositive(tile.width) && isPositive(tile.height));
    COIL_EXPECTS(std::isfinite(gap) && gap >= 0.0F);
}

ItemGrid TileView::gridFor(std::size_t count, float width) const {
    const auto fits = static_cast<std::size_t>((width + m_gap) / (m_tile.width + m_gap));
    return ItemGrid{
        .count = count, .columns = std::max<std::size_t>(fits, 1), .cell = m_tile, .gap = m_gap};
}

} // namespace coil::widgets
