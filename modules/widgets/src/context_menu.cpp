#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/path.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/context_menu.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

namespace {

/// Whether `point` is inside `rect` (left and top edges included, right and bottom excluded).
[[nodiscard]] bool contains(foundation::Rect rect, foundation::Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() &&
           point.x < rect.left() + rect.size.width && point.y < rect.top() + rect.size.height;
}

[[nodiscard]] bool validLength(float value) noexcept {
    return std::isfinite(value) && value >= 0.0F;
}

[[nodiscard]] bool validStyle(const ContextMenuStyle& style) noexcept {
    const foundation::Insets& pad = style.rowPadding;
    return validLength(style.borderWidth) && validLength(style.cornerRadius) &&
           validLength(style.separatorHeight) && validLength(pad.left) && validLength(pad.top) &&
           validLength(pad.right) && validLength(pad.bottom) && validLength(style.menuPadding) &&
           validLength(style.minWidth) && validLength(style.markRoom) &&
           validLength(style.shortcutGap);
}

[[nodiscard]] bool isPointer(const core::Intent& intent) noexcept {
    return std::holds_alternative<core::PointerMove>(intent) ||
           std::holds_alternative<core::PointerDown>(intent) ||
           std::holds_alternative<core::PointerUp>(intent) ||
           std::holds_alternative<core::Scroll>(intent) ||
           std::holds_alternative<core::OpenContextMenu>(intent);
}

} // namespace

std::unique_ptr<ContextMenu> ContextMenu::create(core::UiContext& context,
                                                 const render::TextShaper& shaper,
                                                 ContextMenuStyle style) {
    COIL_EXPECTS(validStyle(style));
    return std::make_unique<ContextMenu>(ConstructionKey{}, context, shaper, style);
}

ContextMenu::ContextMenu(ConstructionKey /*key*/, core::UiContext& context,
                         const render::TextShaper& shaper, ContextMenuStyle style)
    : Widget(context)
    , m_shaper{&shaper}
    , m_style{style} {}

Expected<ContextMenu::Level> ContextMenu::measured(std::vector<MenuItem> items) const {
    const auto measure = [this](const std::string& text) -> Expected<render::MeasuredText> {
        if (text.empty()) {
            return render::MeasuredText{};
        }
        return render::measureText(*m_shaper, m_style.text.font, m_style.text.size, text);
    };
    Level level;
    for (const MenuItem& entry : items) {
        Expected<render::MeasuredText> label = measure(entry.label);
        Expected<render::MeasuredText> shortcut = measure(entry.shortcut);
        if (!label || !shortcut) {
            return std::unexpected{label ? shortcut.error() : label.error()};
        }
        if (const Expected<Level> submenu = measured(entry.submenu); !submenu) {
            return std::unexpected{submenu.error()};
        }
        level.labels.push_back(std::move(*label));
        level.shortcuts.push_back(std::move(*shortcut));
    }
    level.items = std::move(items);
    return level;
}

Expected<void> ContextMenu::open(foundation::Point at, std::vector<MenuItem> items) {
    COIL_EXPECTS(!items.empty());
    Expected<Level> first = measured(std::move(items));
    if (!first) {
        return std::unexpected{first.error()};
    }
    m_levels.clear();
    m_levels.push_back(std::move(*first));
    m_at = at;
    m_open = true;
    m_swallowRelease = false;
    setFocusable(true);
    invalidate();
    return {};
}

void ContextMenu::close() {
    if (!m_open) {
        return;
    }
    highlight(0, std::nullopt);
    m_open = false;
    setFocusable(false);
    requestPopupWindow(std::nullopt);
    invalidate();
}

namespace {

/// The smallest rectangle around `a` and `b`.
foundation::Rect unite(foundation::Rect a, foundation::Rect b) {
    const float left = std::min(a.left(), b.left());
    const float top = std::min(a.top(), b.top());
    return foundation::Rect{.origin = {.x = left, .y = top},
                            .size = {.width = std::max(a.right(), b.right()) - left,
                                     .height = std::max(a.bottom(), b.bottom()) - top}};
}

} // namespace

bool ContextMenu::isLifted() const {
    if (!m_open || m_levels.empty() || !context().popupWindowsAvailable()) {
        return false;
    }
    const foundation::Size size = menuSize(m_levels.front());
    const foundation::Rect area = bounds();
    const foundation::Point at = fromRoot(m_at);
    return at.x + size.width > area.right() || at.y + size.height > area.bottom();
}

void ContextMenu::arrangeContent(foundation::Rect /*contentBounds*/) {
    if (!isLifted()) {
        requestPopupWindow(std::nullopt);
        return;
    }
    // One popup window for every menu that is open: they lie side by side.
    std::optional<foundation::Rect> all;
    for (std::size_t level = 0; level < openLevels(); ++level) {
        if (const std::optional<foundation::Rect> menu = menuBounds(level)) {
            all = all ? unite(*all, *menu) : *menu;
        }
    }
    requestPopupWindow(
        all ? std::optional{core::PopupRequest{.kind = platform::PopupKind::Menu, .area = *all}}
            : std::nullopt);
}

std::size_t ContextMenu::itemCount(std::size_t level) const {
    return m_levels.at(level).items.size();
}

const MenuItem& ContextMenu::item(std::size_t index, std::size_t level) const {
    return m_levels.at(level).items.at(index);
}

std::optional<std::size_t> ContextMenu::highlighted(std::size_t level) const {
    return level < m_levels.size() ? m_levels.at(level).highlighted : std::nullopt;
}

float ContextMenu::rowHeight(const Level& level) const noexcept {
    float tallest = 0.0F;
    for (const render::MeasuredText& line : level.labels) {
        tallest = std::max(tallest, line.size.height);
    }
    return tallest + m_style.rowPadding.top + m_style.rowPadding.bottom;
}

float ContextMenu::separatorRoom(const MenuItem& item, std::size_t index) const {
    return index > 0 && item.separatorAbove ? m_style.separatorHeight : 0.0F;
}

float ContextMenu::tickRoom(const Level& level) const {
    const bool ticks = std::ranges::any_of(
        level.items, [](const MenuItem& entry) { return entry.checked.has_value(); });
    return ticks ? m_style.markRoom : 0.0F;
}

float ContextMenu::iconRoom(const Level& level) const {
    const bool icons = std::ranges::any_of(
        level.items, [](const MenuItem& entry) { return entry.icon.has_value(); });
    return icons ? 22.0F : 0.0F;
}

foundation::Size ContextMenu::menuSize(const Level& level) const {
    float label = 0.0F;
    float shortcut = 0.0F;
    float height = 2.0F * m_style.menuPadding;
    for (std::size_t index = 0; index < level.items.size(); ++index) {
        label = std::max(label, level.labels.at(index).size.width);
        shortcut = std::max(shortcut, level.shortcuts.at(index).size.width);
        height += separatorRoom(level.items.at(index), index) + rowHeight(level);
    }
    const bool arrows = std::ranges::any_of(
        level.items, [](const MenuItem& entry) { return !entry.submenu.empty(); });
    const float width = m_style.rowPadding.left + tickRoom(level) + iconRoom(level) + label +
                        (shortcut > 0.0F ? m_style.shortcutGap + shortcut : 0.0F) +
                        (arrows ? m_style.markRoom : 0.0F) + m_style.rowPadding.right;
    const foundation::Rect area = bounds();
    return foundation::Size{.width = std::min(std::max(m_style.minWidth, width), area.size.width),
                            .height = std::min(height, area.size.height)};
}

std::optional<foundation::Rect> ContextMenu::menuBounds(std::size_t level) const {
    if (level >= openLevels()) {
        return std::nullopt;
    }
    const foundation::Size size = menuSize(m_levels.at(level));
    const foundation::Rect area = bounds();
    foundation::Point at = fromRoot(m_at);
    if (level > 0) {
        // Beside the item it belongs to, which is the highlighted one of the menu before.
        const std::optional<foundation::Rect> before = menuBounds(level - 1);
        const std::optional<std::size_t> owner = highlighted(level - 1);
        const std::optional<foundation::Rect> row =
            owner ? itemBounds(*owner, level - 1) : std::nullopt;
        if (!before || !row) {
            return std::nullopt;
        }
        const bool fits = isLifted() || row->right() + size.width <= area.right();
        at = {.x = fits ? row->right() : row->left() - size.width,
              .y = row->top() - m_style.menuPadding};
    }
    if (isLifted()) {
        return foundation::Rect{.origin = at, .size = size}; // Past the edge, in a popup window.
    }
    // Moved left or up if it would stick out, but never past the top-left corner.
    return foundation::Rect{
        .origin = {.x = std::max(std::min(at.x, area.right() - size.width), area.left()),
                   .y = std::max(std::min(at.y, area.bottom() - size.height), area.top())},
        .size = size};
}

std::optional<foundation::Rect> ContextMenu::itemBounds(std::size_t index,
                                                        std::size_t level) const {
    COIL_EXPECTS(index < itemCount(level));
    const std::optional<foundation::Rect> menu = menuBounds(level);
    if (!menu) {
        return std::nullopt;
    }
    const Level& shown = m_levels.at(level);
    const float height = rowHeight(shown);
    float top = menu->top() + m_style.menuPadding;
    for (std::size_t before = 0; before < index; ++before) {
        top += separatorRoom(shown.items.at(before), before) + height;
    }
    top += separatorRoom(shown.items.at(index), index);
    return foundation::Rect{.origin = {.x = menu->left(), .y = top},
                            .size = {.width = menu->size.width, .height = height}};
}

std::optional<ContextMenu::ItemRef> ContextMenu::itemAt(foundation::Point position) const {
    // The last submenu lies on top.
    for (std::size_t level = openLevels(); level > 0; --level) {
        const std::optional<foundation::Rect> menu = menuBounds(level - 1);
        if (!menu || !contains(*menu, position)) {
            continue;
        }
        for (std::size_t index = 0; index < itemCount(level - 1); ++index) {
            const std::optional<foundation::Rect> row = itemBounds(index, level - 1);
            if (row && contains(*row, position)) {
                return ItemRef{.level = level - 1, .index = index};
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

void ContextMenu::highlight(std::size_t level, std::optional<std::size_t> index) {
    if (level + 1 == m_levels.size() && m_levels.at(level).highlighted == index) {
        return;
    }
    m_levels.erase(std::next(m_levels.begin(), static_cast<std::ptrdiff_t>(level + 1)),
                   m_levels.end());
    m_levels.at(level).highlighted = index;
    invalidate();
}

bool ContextMenu::openSubmenu() {
    const Level& last = m_levels.back();
    if (!last.highlighted || last.items.at(*last.highlighted).submenu.empty()) {
        return false;
    }
    // Measured once already, when the menu opened.
    Expected<Level> submenu = measured(last.items.at(*last.highlighted).submenu);
    if (!submenu) {
        return false;
    }
    m_levels.push_back(std::move(*submenu));
    invalidate();
    return true;
}

void ContextMenu::pointAt(foundation::Point position) {
    const std::optional<ItemRef> over = itemAt(position);
    if (!over) {
        highlight(m_levels.size() - 1, std::nullopt);
        return;
    }
    const bool enabled = item(over->index, over->level).enabled;
    if (enabled && highlighted(over->level) == over->index) {
        // On the way back from its submenu: that stays open, with nothing highlighted.
        if (over->level + 1 < m_levels.size()) {
            highlight(over->level + 1, std::nullopt);
        }
        return;
    }
    highlight(over->level, enabled ? std::optional{over->index} : std::nullopt);
    static_cast<void>(openSubmenu());
}

core::Reply ContextMenu::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::PointerUp>(intent) && m_swallowRelease) {
        m_swallowRelease = false;
        return core::Reply::handled().releasePointer();
    }
    if (!m_open) {
        return core::Reply::unhandled();
    }
    if (isPointer(intent)) {
        return onPointer(intent);
    }
    return onKey(intent);
}

core::Reply ContextMenu::onPointer(const core::Intent& intent) {
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        pointAt(move->position);
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        bool inside = false;
        for (std::size_t level = 0; level < openLevels(); ++level) {
            const std::optional<foundation::Rect> menu = menuBounds(level);
            inside = inside || (menu && contains(*menu, down->position));
        }
        if (!inside) {
            close();
            m_swallowRelease = true;
        }
        return core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent)) {
        if (const std::optional<ItemRef> over = itemAt(up->position);
            over && item(over->index, over->level).enabled) {
            choose(*over);
        }
        return core::Reply::handled().releasePointer();
    }
    // Scroll and OpenContextMenu stop here: nothing under an open menu reacts to them.
    return core::Reply::handled();
}

core::Reply ContextMenu::onKey(const core::Intent& intent) {
    const std::size_t last = m_levels.size() - 1;
    if (std::holds_alternative<core::Cancel>(intent)) {
        if (last > 0) {
            return onNavigate(core::NavigationDirection::Left);
        }
        close();
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::Activate>(intent)) {
        if (const std::optional<std::size_t> index = highlighted(last)) {
            choose({.level = last, .index = *index});
        }
        return core::Reply::handled();
    }
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        return onNavigate(navigate->direction);
    }
    return core::Reply::unhandled();
}

core::Reply ContextMenu::onNavigate(core::NavigationDirection direction) {
    switch (direction) {
    case core::NavigationDirection::Up:
    case core::NavigationDirection::Down:
        step(direction == core::NavigationDirection::Down);
        break;
    case core::NavigationDirection::Right:
        if (openSubmenu()) {
            step(true);
        }
        break;
    case core::NavigationDirection::Left:
        if (m_levels.size() > 1) {
            highlight(m_levels.size() - 2, highlighted(m_levels.size() - 2));
        }
        break;
    case core::NavigationDirection::Next:
    case core::NavigationDirection::Previous:
        break;
    }
    return core::Reply::handled(); // Focus stays in the open menu.
}

void ContextMenu::step(bool forward) {
    const std::size_t last = m_levels.size() - 1;
    const std::optional<std::size_t> from = highlighted(last);
    const std::size_t count = itemCount(last);
    std::size_t index = 0;
    if (from) {
        index = forward ? (*from + 1) % count : (*from + count - 1) % count;
    } else if (!forward) {
        index = count - 1;
    }
    for (std::size_t tried = 0; tried < count; ++tried) {
        if (item(index, last).enabled) {
            highlight(last, index);
            return;
        }
        index = forward ? (index + 1) % count : (index + count - 1) % count;
    }
}

void ContextMenu::choose(ItemRef chosen) {
    const MenuItem& entry = item(chosen.index, chosen.level);
    if (!entry.submenu.empty()) {
        // Already open under the pointer; a key, or a press that came first, opens it here.
        if (chosen.level + 1 == m_levels.size()) {
            highlight(chosen.level, chosen.index);
            static_cast<void>(openSubmenu());
        }
        return;
    }
    // Copied first: the callback may reopen the menu with other items.
    const std::function<void()> action = entry.onChoose;
    close();
    if (action) {
        action();
    }
}

bool ContextMenu::hitTest(foundation::Point /*position*/) const {
    return m_open;
}

void ContextMenu::paint(render::Painter& painter) const {
    for (std::size_t level = 0; level < openLevels(); ++level) {
        paintLevel(painter, level);
    }
}

void ContextMenu::paintLevel(render::Painter& painter, std::size_t level) const {
    const std::optional<foundation::Rect> menu = menuBounds(level);
    if (!menu) {
        return;
    }
    // A popup window is square, and the OS gives it its shadow.
    const bool own = isInPopupWindow();
    const render::CornerRadii radii = render::CornerRadii::all(own ? 0.0F : m_style.cornerRadius);
    if (!own) {
        painter.drawShadow(*menu, radii, m_style.shadow);
    }
    painter.fillRoundedRect(*menu, radii, m_style.background);
    painter.pushClip(*menu);
    for (std::size_t index = 0; index < itemCount(level); ++index) {
        if (const std::optional<foundation::Rect> row = itemBounds(index, level)) {
            paintItem(painter, m_levels.at(level), index, *row);
        }
    }
    painter.popClip();
    painter.strokeBorder(*menu, radii, m_style.borderWidth, m_style.border);
}

void ContextMenu::paintItem(render::Painter& painter, const Level& level, std::size_t index,
                            foundation::Rect row) const {
    const MenuItem& entry = level.items.at(index);
    const foundation::Insets& pad = m_style.rowPadding;
    if (separatorRoom(entry, index) > 0.0F) {
        painter.fillRect(
            foundation::Rect{
                .origin = {.x = row.left() + pad.left,
                           .y = std::floor(row.top() - (m_style.separatorHeight / 2.0F))},
                .size = {.width = std::max(row.size.width - pad.left - pad.left, 0.0F),
                         .height = 1.0F}},
            m_style.separator);
    }
    if (level.highlighted == index) {
        painter.fillRect(row, m_style.highlightedRow);
    }
    const render::Color color = entry.enabled ? m_style.text.color : m_style.disabledText;
    const float middle = row.top() + (row.size.height / 2.0F);
    const auto draw = [&](const render::MeasuredText& line, float left, render::Color ink) {
        painter.drawGlyphRun(
            foundation::Point{.x = left, .y = middle - (line.size.height / 2.0F) + line.baseline},
            line.run, ink);
    };
    const float tickW = tickRoom(level);
    const float iconW = iconRoom(level);
    if (entry.icon.has_value()) {
        constexpr float kIconSz = 16.0F;
        const float ix = row.left() + pad.left + tickW;
        const float iy = std::floor(middle - (kIconSz * 0.5F));
        painter.drawSurface(
            foundation::Rect{.origin = {.x = ix, .y = iy}, .size = {.width = kIconSz, .height = kIconSz}},
            *entry.icon);
    }
    draw(level.labels.at(index), row.left() + pad.left + tickW + iconW, color);
    const render::MeasuredText& shortcut = level.shortcuts.at(index);
    draw(shortcut, row.right() - pad.left - shortcut.size.width,
         level.highlighted == index ? color : m_style.disabledText);
    if (entry.checked.value_or(false)) {
        const float left = row.left() + pad.left;
        render::Path tick;
        tick.moveTo({.x = left, .y = middle})
            .lineTo({.x = left + 3.5F, .y = middle + 3.5F})
            .lineTo({.x = left + 10.0F, .y = middle - 4.0F});
        painter.strokePath(tick, render::StrokeStyle{.width = 1.5F}, color);
    }
    if (!entry.submenu.empty()) {
        const float right = row.right() - pad.left;
        render::Path arrow;
        arrow.moveTo({.x = right - 5.0F, .y = middle - 4.0F})
            .lineTo({.x = right, .y = middle})
            .lineTo({.x = right - 5.0F, .y = middle + 4.0F})
            .close();
        painter.fillPath(arrow, color);
    }
}

core::AutomationInfo ContextMenu::automationInfo() const {
    std::string name;
    for (std::size_t level = 0; level < m_levels.size(); ++level) {
        if (const std::optional<std::size_t> index = highlighted(level)) {
            name = item(*index, level).label;
        }
    }
    return core::AutomationInfo{.role = core::AutomationRole::Menu,
                                .name = std::move(name),
                                .state = core::AutomationState{.enabled = m_open, .focused = false},
                                .actions = {}};
}

std::vector<core::AutomationPart> ContextMenu::automationParts() const {
    return m_open ? partsOf(0) : std::vector<core::AutomationPart>{};
}

std::vector<core::AutomationPart> ContextMenu::partsOf(std::size_t level) const {
    std::vector<core::AutomationPart> parts;
    if (level >= openLevels()) {
        return parts;
    }
    const std::optional<std::size_t> highlight = highlighted(level);
    parts.reserve(itemCount(level));
    for (std::size_t index = 0; index < itemCount(level); ++index) {
        const MenuItem& entry = item(index, level);
        const bool lit = highlight == index;
        core::AutomationPart part{.segment = std::format("item#{}", index),
                                  .info = {.role = core::AutomationRole::MenuItem,
                                           .name = entry.label,
                                           .description = entry.shortcut,
                                           .value = {},
                                           .state = {.enabled = entry.enabled,
                                                     .selected = lit,
                                                     .expanded = lit && !entry.submenu.empty() &&
                                                                 level + 1 < openLevels(),
                                                     .checked = entry.checked.value_or(false)},
                                           .actions = {"press"}},
                                  .bounds = itemBounds(index, level).value_or(foundation::Rect{}),
                                  .children = {}};
        if (part.info.state.expanded) {
            part.children = partsOf(level + 1);
        }
        parts.push_back(std::move(part));
    }
    return parts;
}

} // namespace coil::widgets
