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
#include <coil/widgets/checkbox.hpp>
#include <coil/widgets/pressable.hpp>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

using foundation::Point;
using foundation::Rect;
using foundation::Size;

namespace {

/// What an option or a checkbox is drawn as.
struct Look {
    bool enabled = true;
    bool hovered = false;
    bool focused = false;
    bool filled = false;
};

float widthOf(const CheckStyle& style, const render::MeasuredText& line) {
    return line.run.glyphs.empty() ? style.boxSize : style.boxSize + style.gap + line.size.width;
}

float heightOf(const CheckStyle& style, const render::MeasuredText& line) {
    return std::max({style.rowHeight, style.boxSize, line.size.height});
}

/// The box at the start of `row`.
Rect boxIn(const CheckStyle& style, Rect row) {
    return Rect{
        .origin = {.x = row.left(), .y = row.top() + ((row.size.height - style.boxSize) / 2.0F)},
        .size = {.width = style.boxSize, .height = style.boxSize}};
}

/// Draws the box, round if its radius says so, and the text beside it.
void paintRow(render::Painter& painter, const CheckStyle& style, Rect row,
              const render::MeasuredText& line, Look look, float radius) {
    const Rect box = boxIn(style, row);
    const render::CornerRadii radii = render::CornerRadii::all(radius);
    render::Color fill = style.background;
    if (look.filled) {
        fill = look.enabled ? style.checked : style.disabledText;
    }
    painter.fillRoundedRect(box, radii, fill);
    render::Color border = look.hovered ? style.hoveredBorder : style.border;
    if (look.focused) {
        border = style.focusRing;
    }
    if (!look.filled || look.focused) {
        painter.strokeBorder(box, radii, 1.0F, look.enabled ? border : style.border);
    }
    painter.drawGlyphRun(
        Point{.x = box.right() + style.gap,
              .y = row.top() + ((row.size.height - line.size.height) / 2.0F) + line.baseline},
        line.run, look.enabled ? style.text.color : style.disabledText);
}

} // namespace

Expected<std::unique_ptr<Checkbox>> Checkbox::create(core::UiContext& context,
                                                     const render::TextShaper& shaper,
                                                     CheckStyle style, std::string text) {
    Expected<render::MeasuredText> line =
        render::measureText(shaper, style.text.font, style.text.size, text);
    if (!line) {
        return std::unexpected{line.error()};
    }
    return std::make_unique<Checkbox>(ConstructionKey{}, context, style, std::move(text),
                                      std::move(*line));
}

Checkbox::Checkbox(ConstructionKey /*key*/, core::UiContext& context, CheckStyle style,
                   std::string text, render::MeasuredText line)
    : Pressable(context)
    , m_style{style}
    , m_text{std::move(text)}
    , m_line{std::move(line)} {}

void Checkbox::setState(CheckState state) {
    if (state != m_state) {
        m_state = state;
        invalidate();
    }
}

void Checkbox::setOnChange(std::function<void(bool)> onChange) {
    m_onChange = std::move(onChange);
}

void Checkbox::clicked() {
    setChecked(!isChecked());
    if (m_onChange) {
        m_onChange(isChecked());
    }
}

Size Checkbox::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(
        Size{.width = widthOf(m_style, m_line), .height = heightOf(m_style, m_line)});
}

void Checkbox::paint(render::Painter& painter) const {
    const Rect row = contentBounds();
    paintRow(painter, m_style, row, m_line,
             Look{.enabled = isEnabled(),
                  .hovered = isHovered(),
                  .focused = isFocused() && isEnabled(),
                  .filled = m_state != CheckState::Unchecked},
             m_style.cornerRadius);
    if (m_state == CheckState::Unchecked) {
        return;
    }
    // The marks are drawn on a box of 16 x 16.
    const Rect box = boxIn(m_style, row);
    const float unit = m_style.boxSize / 16.0F;
    const auto at = [&box, unit](float x, float y) {
        return Point{.x = box.left() + (x * unit), .y = box.top() + (y * unit)};
    };
    render::Path mark;
    if (m_state == CheckState::Mixed) {
        mark.moveTo(at(4.0F, 8.0F)).lineTo(at(12.0F, 8.0F));
    } else {
        mark.moveTo(at(3.8F, 8.4F)).lineTo(at(6.8F, 11.2F)).lineTo(at(12.2F, 5.0F));
    }
    painter.strokePath(mark,
                       render::StrokeStyle{.width = 2.0F * unit,
                                           .cap = render::LineCap::Round,
                                           .join = render::LineJoin::Round,
                                           .dashes = {}},
                       m_style.mark);
}

core::AutomationInfo Checkbox::automationInfo() const {
    return core::AutomationInfo{.role = core::AutomationRole::CheckBox,
                                .name = m_text,
                                .value = isChecked(),
                                .state = core::AutomationState{.enabled = isEnabled(),
                                                               .focused = isFocused(),
                                                               .checked = isChecked()},
                                .actions = {"press"}};
}

Expected<std::unique_ptr<RadioGroup>> RadioGroup::create(core::UiContext& context,
                                                         const render::TextShaper& shaper,
                                                         CheckStyle style,
                                                         std::span<const std::string> options) {
    if (options.empty()) {
        return makeUnexpected(ErrorCode::InvalidArgument, "a radio group needs an option");
    }
    std::vector<Option> measured;
    measured.reserve(options.size());
    for (const std::string& text : options) {
        Expected<render::MeasuredText> line =
            render::measureText(shaper, style.text.font, style.text.size, text);
        if (!line) {
            return std::unexpected{line.error()};
        }
        measured.push_back(Option{.text = text, .line = std::move(*line)});
    }
    return std::make_unique<RadioGroup>(ConstructionKey{}, context, style, std::move(measured));
}

RadioGroup::RadioGroup(ConstructionKey /*key*/, core::UiContext& context, CheckStyle style,
                       std::vector<Option> options)
    : Widget(context)
    , m_style{style}
    , m_options{std::move(options)} {
    setFocusable(true);
}

void RadioGroup::select(std::size_t index) {
    COIL_EXPECTS(index < m_options.size());
    if (index != m_selected) {
        m_selected = index;
        invalidate();
    }
}

void RadioGroup::setOnChange(std::function<void(std::size_t)> onChange) {
    m_onChange = std::move(onChange);
}

void RadioGroup::choose(std::size_t index) {
    if (index == m_selected) {
        return;
    }
    select(index);
    if (m_onChange) {
        m_onChange(index);
    }
}

void RadioGroup::hover(std::optional<std::size_t> option) {
    if (option != m_hovered) {
        m_hovered = option;
        invalidate();
    }
}

Rect RadioGroup::optionBounds(std::size_t index) const {
    COIL_EXPECTS(index < m_options.size());
    const Rect content = contentBounds();
    const float height = heightOf(m_style, m_options.front().line);
    return Rect{
        .origin = {.x = content.left(), .y = content.top() + (height * static_cast<float>(index))},
        .size = {.width = content.size.width, .height = height}};
}

std::optional<std::size_t> RadioGroup::optionAt(Point position) const {
    const Rect content = contentBounds();
    if (position.x < content.left() || position.x >= content.right()) {
        return std::nullopt;
    }
    for (std::size_t index = 0; index < m_options.size(); ++index) {
        const Rect option = optionBounds(index);
        if (position.y >= option.top() && position.y < option.bottom()) {
            return index;
        }
    }
    return std::nullopt;
}

core::Reply RadioGroup::onNavigate(core::NavigationDirection direction) {
    const bool back =
        direction == core::NavigationDirection::Up || direction == core::NavigationDirection::Left;
    const bool forth = direction == core::NavigationDirection::Down ||
                       direction == core::NavigationDirection::Right;
    if (back && m_selected > 0) {
        choose(m_selected - 1);
    } else if (forth && m_selected + 1 < m_options.size()) {
        choose(m_selected + 1);
    } else {
        return core::Reply::unhandled();
    }
    return core::Reply::handled();
}

core::Reply RadioGroup::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::FocusGained>(intent) ||
        std::holds_alternative<core::FocusLost>(intent)) {
        m_focused = std::holds_alternative<core::FocusGained>(intent);
        invalidate();
        return core::Reply::handled();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        hover(optionAt(move->position));
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::PointerLeave>(intent)) {
        hover(std::nullopt);
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent);
        down != nullptr && down->button == platform::PointerButton::Primary) {
        m_pressed = optionAt(down->position);
        return core::Reply::handled().capturePointer();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && up->button == platform::PointerButton::Primary) {
        const std::optional<std::size_t> pressed = std::exchange(m_pressed, std::nullopt);
        if (pressed && pressed == optionAt(up->position)) {
            choose(*pressed);
        }
        return core::Reply::handled().releasePointer();
    }
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        return onNavigate(navigate->direction);
    }
    return core::Reply::unhandled();
}

Size RadioGroup::measureContent(const layout::BoxConstraints& constraints) {
    Size size;
    for (const Option& option : m_options) {
        size.width = std::max(size.width, widthOf(m_style, option.line));
        size.height += heightOf(m_style, option.line);
    }
    return constraints.constrain(size);
}

void RadioGroup::paint(render::Painter& painter) const {
    const float radius = m_style.boxSize / 2.0F;
    for (std::size_t index = 0; index < m_options.size(); ++index) {
        const Rect row = optionBounds(index);
        const bool selected = index == m_selected;
        paintRow(painter, m_style, row, m_options.at(index).line,
                 Look{.enabled = isEnabled(),
                      .hovered = index == m_hovered,
                      .focused = m_focused && selected && isEnabled(),
                      .filled = selected},
                 radius);
        if (selected) {
            const Rect box = boxIn(m_style, row);
            const float edge = radius * 0.6F;
            const float side = m_style.boxSize - (2.0F * edge);
            const Rect dot{.origin = {.x = box.left() + edge, .y = box.top() + edge},
                           .size = {.width = side, .height = side}};
            painter.fillRoundedRect(dot, render::CornerRadii::all(radius), m_style.mark);
        }
    }
}

core::AutomationInfo RadioGroup::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::List,
        .value = m_options.at(m_selected).text,
        .state = core::AutomationState{.enabled = isEnabled(), .focused = m_focused},
        .actions = {}};
}

} // namespace coil::widgets
