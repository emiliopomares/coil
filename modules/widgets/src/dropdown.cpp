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
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/dropdown.hpp>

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

namespace detail {

/// Shared by a dropdown and its popup, which live in different parts of the tree and may be
/// destroyed in either order, hence shared ownership.
struct DropdownState {
    DropdownStyle style;
    std::vector<std::string> options;
    std::vector<render::MeasuredText> measured;
    std::size_t selected = 0;
    std::optional<std::size_t> highlighted; ///< Set while open.
    foundation::Rect anchor{}; ///< The dropdown's bounds from its last layout, in root DIPs.
    std::function<void(std::size_t)> onSelect;

    [[nodiscard]] bool isOpen() const noexcept { return highlighted.has_value(); }

    [[nodiscard]] const render::MeasuredText& text(std::size_t index) const {
        return *std::next(measured.begin(), static_cast<std::ptrdiff_t>(index));
    }

    [[nodiscard]] float widestText() const noexcept {
        float widest = 0.0F;
        for (const render::MeasuredText& line : measured) {
            widest = std::max(widest, line.size.width);
        }
        return widest;
    }

    [[nodiscard]] float lineHeight() const noexcept {
        float tallest = 0.0F;
        for (const render::MeasuredText& line : measured) {
            tallest = std::max(tallest, line.size.height);
        }
        return tallest;
    }

    [[nodiscard]] float rowHeight() const noexcept {
        return lineHeight() + style.rowPadding.top + style.rowPadding.bottom;
    }

    /// Closes the list on `index`, calling onSelect if the selection changed.
    void choose(std::size_t index) {
        highlighted.reset();
        if (index == selected) {
            return;
        }
        selected = index;
        if (onSelect) {
            onSelect(index);
        }
    }
};

} // namespace detail

namespace {

/// Whether `point` is inside `rect` (left and top edges included, right and bottom excluded).
[[nodiscard]] bool contains(foundation::Rect rect, foundation::Point point) noexcept {
    return point.x >= rect.left() && point.y >= rect.top() &&
           point.x < rect.left() + rect.size.width && point.y < rect.top() + rect.size.height;
}

[[nodiscard]] bool validLength(float value) noexcept {
    return std::isfinite(value) && value >= 0.0F;
}

[[nodiscard]] bool validInsets(const foundation::Insets& insets) noexcept {
    return validLength(insets.left) && validLength(insets.top) && validLength(insets.right) &&
           validLength(insets.bottom);
}

/// Draws `line` with its left edge at `left`, vertically centred in `row`.
void drawLine(render::Painter& painter, const render::MeasuredText& line, float left,
              foundation::Rect row, render::Color color) {
    const float top = row.top() + ((row.size.height - line.size.height) / 2.0F);
    painter.drawGlyphRun(foundation::Point{.x = left, .y = top + line.baseline}, line.run, color);
}

/// A downward triangle `width` wide, its top edge centred on `centre`, as rows one DIP high.
void drawArrow(render::Painter& painter, foundation::Point centre, float width,
               render::Color color) {
    const int rows = static_cast<int>(width / 2.0F);
    const auto height = static_cast<float>(rows);
    for (int index = 0; index < rows; ++index) {
        const auto row = static_cast<float>(index);
        const float rowWidth = width - (2.0F * row);
        painter.fillRect(foundation::Rect{.origin = {.x = centre.x - (rowWidth / 2.0F),
                                                     .y = centre.y - (height / 2.0F) + row},
                                          .size = {.width = rowWidth, .height = 1.0F}},
                         color);
    }
}

} // namespace

Expected<std::unique_ptr<Dropdown>>
Dropdown::create(core::UiContext& context, const render::TextShaper& shaper, DropdownStyle style,
                 std::vector<std::string> options, std::size_t selected) {
    COIL_EXPECTS(!options.empty() && selected < options.size());
    COIL_EXPECTS(validLength(style.borderWidth) && validLength(style.focusRingWidth) &&
                 validLength(style.cornerRadius) && validInsets(style.padding) &&
                 validLength(style.arrowSize) && validLength(style.arrowGap) &&
                 validInsets(style.rowPadding) && validLength(style.listPadding) &&
                 validLength(style.listGap));
    std::vector<render::MeasuredText> measured;
    measured.reserve(options.size());
    for (const std::string& option : options) {
        Expected<render::MeasuredText> line =
            render::measureText(shaper, style.text.font, style.text.size, option);
        if (!line) {
            return std::unexpected{line.error()};
        }
        measured.push_back(std::move(*line));
    }
    auto state = std::make_shared<detail::DropdownState>();
    state->style = style;
    state->options = std::move(options);
    state->measured = std::move(measured);
    state->selected = selected;
    return std::make_unique<Dropdown>(ConstructionKey{}, context, std::move(state));
}

Dropdown::Dropdown(ConstructionKey /*key*/, core::UiContext& context,
                   std::shared_ptr<detail::DropdownState> state)
    : Widget(context)
    , m_state{std::move(state)} {
    setFocusable(true);
}

std::unique_ptr<DropdownPopup> Dropdown::takePopup() {
    COIL_EXPECTS(!m_popupTaken);
    m_popupTaken = true;
    return std::make_unique<DropdownPopup>(DropdownPopup::ConstructionKey{}, context(), m_state);
}

void Dropdown::setOnSelect(std::function<void(std::size_t)> onSelect) {
    m_state->onSelect = std::move(onSelect);
}

void Dropdown::setSelected(std::size_t index) {
    COIL_EXPECTS(index < m_state->options.size());
    m_state->selected = index;
    invalidate();
}

std::size_t Dropdown::selected() const noexcept {
    return m_state->selected;
}

const std::vector<std::string>& Dropdown::options() const noexcept {
    return m_state->options;
}

bool Dropdown::isOpen() const noexcept {
    return m_state->isOpen();
}

std::optional<std::size_t> Dropdown::highlighted() const noexcept {
    return m_state->highlighted;
}

void Dropdown::close() {
    if (m_state->isOpen()) {
        m_state->highlighted.reset();
        invalidate();
    }
}

void Dropdown::open() {
    m_state->highlighted = m_state->selected;
    invalidate();
}

core::Reply Dropdown::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::PointerEnter>(intent)) {
        update(m_hovered, true);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::PointerLeave>(intent)) {
        update(m_hovered, false);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusGained>(intent)) {
        update(m_focused, true);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusLost>(intent)) {
        update(m_focused, false);
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::PointerDown>(intent) ||
        std::holds_alternative<core::PointerUp>(intent)) {
        return onPress(intent);
    }
    return onKey(intent);
}

core::Reply Dropdown::onPress(const core::Intent& intent) {
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        if (down->button != platform::PointerButton::Primary) {
            return core::Reply::unhandled();
        }
        update(m_pressed, true);
        return core::Reply::handled().capturePointer();
    }
    const auto* up = std::get_if<core::PointerUp>(&intent);
    if (up == nullptr || up->button != platform::PointerButton::Primary || !m_pressed) {
        return core::Reply::unhandled();
    }
    update(m_pressed, false);
    if (contains(contentBounds(), up->position)) {
        if (m_state->isOpen()) {
            close();
        } else {
            open();
        }
    }
    return core::Reply::handled().releasePointer();
}

core::Reply Dropdown::onKey(const core::Intent& intent) {
    const std::optional<std::size_t> highlighted = m_state->highlighted;
    if (std::holds_alternative<core::Activate>(intent)) {
        if (highlighted) {
            m_state->choose(*highlighted);
            invalidate();
        } else {
            open();
        }
        return core::Reply::handled();
    }
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        if (!highlighted) {
            return core::Reply::unhandled();
        }
        // Up and Down move the highlight; the other directions stay in the open list.
        if (navigate->direction == core::NavigationDirection::Up && *highlighted > 0) {
            m_state->highlighted = *highlighted - 1;
            invalidate();
        } else if (navigate->direction == core::NavigationDirection::Down &&
                   *highlighted + 1 < m_state->options.size()) {
            m_state->highlighted = *highlighted + 1;
            invalidate();
        }
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::Cancel>(intent)) {
        if (highlighted) {
            close();
            return core::Reply::handled();
        }
        if (m_pressed) {
            update(m_pressed, false);
            return core::Reply::handled();
        }
    }
    return core::Reply::unhandled();
}

foundation::Size Dropdown::measureContent(const layout::BoxConstraints& constraints) {
    const DropdownStyle& style = m_state->style;
    return constraints.constrain(foundation::Size{
        .width = style.padding.left + m_state->widestText() + style.arrowGap + style.arrowSize +
                 style.padding.right,
        .height = style.padding.top + m_state->lineHeight() + style.padding.bottom});
}

void Dropdown::arrangeContent(foundation::Rect contentBounds) {
    m_state->anchor = toRoot(contentBounds);
}

void Dropdown::paint(render::Painter& painter) const {
    const DropdownStyle& style = m_state->style;
    const foundation::Rect content = contentBounds();
    render::Color background = style.normal;
    if (m_pressed || m_state->isOpen()) {
        background = style.active;
    } else if (m_hovered) {
        background = style.hovered;
    }
    const render::CornerRadii radii = render::CornerRadii::all(style.cornerRadius);
    painter.fillRoundedRect(content, radii, background);
    painter.strokeBorder(content, radii, style.borderWidth, style.border);
    if (m_focused) {
        painter.strokeBorder(content, radii, style.focusRingWidth, style.focusRing);
    }
    const foundation::Rect inside{
        .origin = {.x = content.left() + style.padding.left,
                   .y = content.top() + style.padding.top},
        .size = {
            .width = std::max(content.size.width - style.padding.left - style.padding.right, 0.0F),
            .height =
                std::max(content.size.height - style.padding.top - style.padding.bottom, 0.0F)}};
    const float textRoom = std::max(inside.size.width - style.arrowGap - style.arrowSize, 0.0F);
    painter.pushClip(foundation::Rect{.origin = inside.origin,
                                      .size = {.width = textRoom, .height = inside.size.height}});
    drawLine(painter, m_state->text(m_state->selected), inside.left(), inside, style.text.color);
    painter.popClip();
    drawArrow(painter,
              foundation::Point{.x = inside.left() + inside.size.width - (style.arrowSize / 2.0F),
                                .y = inside.top() + (inside.size.height / 2.0F)},
              style.arrowSize, style.arrow);
}

core::AutomationInfo Dropdown::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::Button,
        .name =
            *std::next(m_state->options.begin(), static_cast<std::ptrdiff_t>(m_state->selected)),
        .state = core::AutomationState{.enabled = true, .focused = m_focused},
        .actions = std::vector<std::string>{"press"}};
}

void Dropdown::update(bool& flag, bool value) {
    if (flag != value) {
        flag = value;
        invalidate();
    }
}

DropdownPopup::DropdownPopup(ConstructionKey /*key*/, core::UiContext& context,
                             std::shared_ptr<detail::DropdownState> state)
    : Widget(context)
    , m_state{std::move(state)} {}

std::optional<foundation::Rect> DropdownPopup::listBounds() const {
    if (!m_state->isOpen()) {
        return std::nullopt;
    }
    const DropdownStyle& style = m_state->style;
    const foundation::Rect area = bounds();
    const foundation::Rect anchor = fromRoot(m_state->anchor);
    const auto rows = static_cast<float>(m_state->options.size());
    const foundation::Size size{
        .width =
            std::min(std::max(anchor.size.width, m_state->widestText() + style.rowPadding.left +
                                                     style.rowPadding.right),
                     area.size.width),
        .height = (rows * m_state->rowHeight()) + (2.0F * style.listPadding)};
    // Left-aligned with the dropdown, moved left if it would stick out on the right.
    const float right = area.left() + area.size.width;
    const float left = std::max(std::min(anchor.left(), right - size.width), area.left());
    const float below = anchor.top() + anchor.size.height + style.listGap;
    const float above = anchor.top() - style.listGap - size.height;
    const bool fitsBelow = below + size.height <= area.top() + area.size.height;
    const float top = fitsBelow || above < area.top() ? below : above;
    return foundation::Rect{.origin = {.x = left, .y = top}, .size = size};
}

std::optional<foundation::Rect> DropdownPopup::rowBounds(std::size_t index) const {
    COIL_EXPECTS(index < m_state->options.size());
    const std::optional<foundation::Rect> list = listBounds();
    if (!list) {
        return std::nullopt;
    }
    const float height = m_state->rowHeight();
    return foundation::Rect{.origin = {.x = list->left(),
                                       .y = list->top() + m_state->style.listPadding +
                                            (static_cast<float>(index) * height)},
                            .size = {.width = list->size.width, .height = height}};
}

std::optional<std::size_t> DropdownPopup::rowAt(foundation::Point position) const {
    for (std::size_t index = 0; index < m_state->options.size(); ++index) {
        const std::optional<foundation::Rect> row = rowBounds(index);
        if (row && contains(*row, position)) {
            return index;
        }
    }
    return std::nullopt;
}

core::Reply DropdownPopup::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::PointerUp>(intent) && m_swallowRelease) {
        m_swallowRelease = false;
        return core::Reply::handled().releasePointer();
    }
    if (!m_state->isOpen()) {
        return core::Reply::unhandled();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        if (const std::optional<std::size_t> row = rowAt(move->position);
            row && row != m_state->highlighted) {
            m_state->highlighted = row;
            invalidate();
        }
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        const std::optional<foundation::Rect> list = listBounds();
        if (list && contains(*list, down->position)) {
            return core::Reply::handled().capturePointer();
        }
        m_state->highlighted.reset();
        m_swallowRelease = true;
        invalidate();
        return core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent)) {
        if (const std::optional<std::size_t> row = rowAt(up->position)) {
            m_state->choose(*row);
            invalidate();
        }
        return core::Reply::handled().releasePointer();
    }
    if (std::holds_alternative<core::Scroll>(intent)) {
        return core::Reply::handled();
    }
    return core::Reply::unhandled();
}

bool DropdownPopup::hitTest(foundation::Point /*position*/) const {
    return m_state->isOpen();
}

void DropdownPopup::paint(render::Painter& painter) const {
    const std::optional<foundation::Rect> list = listBounds();
    if (!list) {
        return;
    }
    const DropdownStyle& style = m_state->style;
    const render::CornerRadii radii = render::CornerRadii::all(style.cornerRadius);
    painter.drawShadow(*list, radii, style.shadow);
    painter.fillRoundedRect(*list, radii, style.listBackground);
    painter.pushClip(*list);
    for (std::size_t index = 0; index < m_state->options.size(); ++index) {
        const std::optional<foundation::Rect> row = rowBounds(index);
        if (!row) {
            continue;
        }
        if (m_state->highlighted == index) {
            painter.fillRect(*row, style.highlightedRow);
        } else if (m_state->selected == index) {
            painter.fillRect(*row, style.selectedRow);
        }
        drawLine(painter, m_state->text(index), row->left() + style.rowPadding.left, *row,
                 style.text.color);
    }
    painter.popClip();
    painter.strokeBorder(*list, radii, style.borderWidth, style.listBorder);
}

core::AutomationInfo DropdownPopup::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::List,
                                .name = *std::next(m_state->options.begin(),
                                                   static_cast<std::ptrdiff_t>(m_state->selected)),
                                .state = core::AutomationState{.enabled = m_state->isOpen()},
                                .actions = {}};
}

} // namespace coil::widgets
