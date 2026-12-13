#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/context_menu.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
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
           validLength(style.minWidth);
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

Expected<void> ContextMenu::open(foundation::Point at, std::vector<MenuItem> items) {
    COIL_EXPECTS(!items.empty());
    std::vector<render::MeasuredText> measured;
    measured.reserve(items.size());
    for (const MenuItem& entry : items) {
        Expected<render::MeasuredText> line =
            render::measureText(*m_shaper, m_style.text.font, m_style.text.size, entry.label);
        if (!line) {
            return std::unexpected{line.error()};
        }
        measured.push_back(std::move(*line));
    }
    m_items = std::move(items);
    m_measured = std::move(measured);
    m_at = at;
    m_highlighted.reset();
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
    m_open = false;
    m_highlighted.reset();
    setFocusable(false);
    invalidate();
}

const MenuItem& ContextMenu::item(std::size_t index) const {
    COIL_EXPECTS(index < m_items.size());
    return *std::next(m_items.begin(), static_cast<std::ptrdiff_t>(index));
}

float ContextMenu::rowHeight() const noexcept {
    float tallest = 0.0F;
    for (const render::MeasuredText& line : m_measured) {
        tallest = std::max(tallest, line.size.height);
    }
    return tallest + m_style.rowPadding.top + m_style.rowPadding.bottom;
}

float ContextMenu::separatorRoom(std::size_t index) const {
    return index > 0 && item(index).separatorAbove ? m_style.separatorHeight : 0.0F;
}

std::optional<foundation::Rect> ContextMenu::menuBounds() const {
    if (!m_open) {
        return std::nullopt;
    }
    float widest = 0.0F;
    for (const render::MeasuredText& line : m_measured) {
        widest = std::max(widest, line.size.width);
    }
    float height = 2.0F * m_style.menuPadding;
    for (std::size_t index = 0; index < m_items.size(); ++index) {
        height += separatorRoom(index) + rowHeight();
    }
    const foundation::Rect area = bounds();
    const foundation::Size size{
        .width = std::min(
            std::max(m_style.minWidth, m_style.rowPadding.left + widest + m_style.rowPadding.right),
            area.size.width),
        .height = std::min(height, area.size.height)};
    // At the point; moved left or up if it would stick out, but never past the top-left corner.
    const float left =
        std::max(std::min(m_at.x, area.left() + area.size.width - size.width), area.left());
    const float top =
        std::max(std::min(m_at.y, area.top() + area.size.height - size.height), area.top());
    return foundation::Rect{.origin = {.x = left, .y = top}, .size = size};
}

std::optional<foundation::Rect> ContextMenu::itemBounds(std::size_t index) const {
    COIL_EXPECTS(index < m_items.size());
    const std::optional<foundation::Rect> menu = menuBounds();
    if (!menu) {
        return std::nullopt;
    }
    float top = menu->top() + m_style.menuPadding;
    for (std::size_t before = 0; before < index; ++before) {
        top += separatorRoom(before) + rowHeight();
    }
    top += separatorRoom(index);
    return foundation::Rect{.origin = {.x = menu->left(), .y = top},
                            .size = {.width = menu->size.width, .height = rowHeight()}};
}

std::optional<std::size_t> ContextMenu::itemAt(foundation::Point position) const {
    for (std::size_t index = 0; index < m_items.size(); ++index) {
        const std::optional<foundation::Rect> row = itemBounds(index);
        if (row && contains(*row, position)) {
            return index;
        }
    }
    return std::nullopt;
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
        const std::optional<std::size_t> row = itemAt(move->position);
        setHighlighted(row && item(*row).enabled ? row : std::nullopt);
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        const std::optional<foundation::Rect> menu = menuBounds();
        if (!menu || !contains(*menu, down->position)) {
            close();
            m_swallowRelease = true;
        }
        return core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent)) {
        if (const std::optional<std::size_t> row = itemAt(up->position);
            row && item(*row).enabled) {
            choose(*row);
        }
        return core::Reply::handled().releasePointer();
    }
    // Scroll and OpenContextMenu stop here: nothing under an open menu reacts to them.
    return core::Reply::handled();
}

core::Reply ContextMenu::onKey(const core::Intent& intent) {
    if (std::holds_alternative<core::Cancel>(intent)) {
        close();
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::Activate>(intent)) {
        if (m_highlighted) {
            choose(*m_highlighted);
        }
        return core::Reply::handled();
    }
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        if (navigate->direction == core::NavigationDirection::Up ||
            navigate->direction == core::NavigationDirection::Down) {
            step(navigate->direction == core::NavigationDirection::Down);
        }
        return core::Reply::handled(); // Focus stays in the open menu.
    }
    return core::Reply::unhandled();
}

void ContextMenu::step(bool forward) {
    const std::size_t count = m_items.size();
    std::size_t index = 0;
    if (m_highlighted) {
        index = forward ? (*m_highlighted + 1) % count : (*m_highlighted + count - 1) % count;
    } else if (!forward) {
        index = count - 1;
    }
    for (std::size_t tried = 0; tried < count; ++tried) {
        if (item(index).enabled) {
            setHighlighted(index);
            return;
        }
        index = forward ? (index + 1) % count : (index + count - 1) % count;
    }
}

void ContextMenu::setHighlighted(std::optional<std::size_t> index) {
    if (index != m_highlighted) {
        m_highlighted = index;
        invalidate();
    }
}

void ContextMenu::choose(std::size_t index) {
    // Copied first: the callback may reopen the menu with other items.
    const std::function<void()> action = item(index).onChoose;
    close();
    if (action) {
        action();
    }
}

bool ContextMenu::hitTest(foundation::Point /*position*/) const {
    return m_open;
}

void ContextMenu::paint(render::Painter& painter) const {
    const std::optional<foundation::Rect> menu = menuBounds();
    if (!menu) {
        return;
    }
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    painter.fillRoundedRect(*menu, radii, m_style.background);
    painter.pushClip(*menu);
    for (std::size_t index = 0; index < m_items.size(); ++index) {
        const std::optional<foundation::Rect> row = itemBounds(index);
        if (!row) {
            continue;
        }
        if (separatorRoom(index) > 0.0F) {
            painter.fillRect(
                foundation::Rect{
                    .origin = {.x = row->left() + m_style.rowPadding.left,
                               .y = std::floor(row->top() - (m_style.separatorHeight / 2.0F))},
                    .size = {.width = std::max(row->size.width - m_style.rowPadding.left -
                                                   m_style.rowPadding.left,
                                               0.0F),
                             .height = 1.0F}},
                m_style.separator);
        }
        if (m_highlighted == index) {
            painter.fillRect(*row, m_style.highlightedRow);
        }
        const render::MeasuredText& line =
            *std::next(m_measured.begin(), static_cast<std::ptrdiff_t>(index));
        const float top = row->top() + ((row->size.height - line.size.height) / 2.0F);
        painter.drawGlyphRun(
            foundation::Point{.x = row->left() + m_style.rowPadding.left, .y = top + line.baseline},
            line.run, item(index).enabled ? m_style.text.color : m_style.disabledText);
    }
    painter.popClip();
    painter.strokeBorder(*menu, radii, m_style.borderWidth, m_style.border);
}

core::AutomationInfo ContextMenu::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::Menu,
                                .name = m_highlighted ? item(*m_highlighted).label : std::string{},
                                .state = core::AutomationState{.enabled = m_open, .focused = false},
                                .actions = {}};
}

} // namespace coil::widgets
