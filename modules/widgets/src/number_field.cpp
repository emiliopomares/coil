#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/linear_layout.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/number_field.hpp>
#include <coil/widgets/panels.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <functional>
#include <istream>
#include <locale>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

using foundation::Point;
using foundation::Rect;

namespace {

/// How far a press may move and still be a click, in DIPs.
constexpr float kDragThreshold = 3.0F;
constexpr float kStripWidth = 3.0F;
constexpr float kLabelGap = 6.0F;
constexpr int kMostDecimals = 15;

/// `value` with `decimals` digits after the point, and no minus before a zero.
/// What a field shows for several numbers that differ.
constexpr std::string_view kMixed = "\u2014";

std::string formatted(double value, int decimals) {
    std::string text = std::format("{:.{}f}", value, decimals);
    if (text.starts_with('-') && text.find_first_of("123456789") == std::string::npos) {
        text.erase(0, 1);
    }
    return text;
}

} // namespace

std::optional<double> parseNumber(const std::string& text) {
    std::string pointed = text;
    if (std::ranges::count(pointed, ',') == 1 && !pointed.contains('.')) {
        std::ranges::replace(pointed, ',', '.');
    }
    // A stream, since not every supported standard library has std::from_chars for double.
    std::istringstream stream{pointed};
    stream.imbue(std::locale::classic());
    double value = 0.0;
    if (!(stream >> value) || !std::isfinite(value)) {
        return std::nullopt;
    }
    if (!stream.eof()) {
        stream >> std::ws;
    }
    return stream.eof() ? std::optional{value} : std::nullopt;
}

Expected<std::unique_ptr<NumberField>> NumberField::create(core::UiContext& context,
                                                           const render::TextShaper& shaper,
                                                           platform::Clipboard* clipboard,
                                                           TextFieldStyle style,
                                                           const NumberFieldOptions& options) {
    if (!options.range.isValid() || !std::isfinite(options.value) ||
        !std::isfinite(options.dragStep) || options.dragStep <= 0.0 || options.decimals < 0 ||
        options.decimals > kMostDecimals) {
        return makeUnexpected(ErrorCode::InvalidArgument, "the number field's options");
    }
    Expected<render::MeasuredText> label =
        render::measureText(shaper, style.text.font, style.text.size, options.label);
    if (!label) {
        return std::unexpected{label.error()};
    }
    auto field = std::make_unique<NumberField>(ConstructionKey{}, context, shaper, clipboard, style,
                                               options, std::move(*label));
    field->m_value = options.range.fit(options.value);
    // Measured here once, so that showing other numbers cannot fail.
    if (const Expected<void> shown = field->showText(formatted(field->m_value, options.decimals));
        !shown) {
        return std::unexpected{shown.error()};
    }
    return field;
}

NumberField::NumberField(ConstructionKey /*key*/, core::UiContext& context,
                         const render::TextShaper& shaper, platform::Clipboard* clipboard,
                         TextFieldStyle style, NumberFieldOptions options,
                         render::MeasuredText label)
    : LineEditor(context, shaper, clipboard,
                 [&style, &options, &label] {
                     if (!options.label.empty()) {
                         style.padding.left += label.size.width + kLabelGap;
                     }
                     return style;
                 }())
    , m_options{std::move(options)}
    , m_label{std::move(label)} {}

void NumberField::setOnChange(std::function<void(double)> onChange) {
    m_onChange = std::move(onChange);
}

void NumberField::setOnCommit(std::function<void(double)> onCommit) {
    m_onCommit = std::move(onCommit);
}

void NumberField::setMixed(bool mixed) {
    if (mixed != m_mixed && !m_drag) {
        m_mixed = mixed;
        if (!m_editing) {
            showValue();
        }
    }
}

void NumberField::showValue() {
    setValid(true);
    if (const std::string text =
            m_mixed ? std::string{kMixed} : formatted(m_value, m_options.decimals);
        text != this->text()) {
        const Expected<void> shown = showText(text);
        COIL_EXPECTS(shown.has_value());
    }
}

void NumberField::setValue(double value) {
    COIL_EXPECTS(std::isfinite(value));
    if (m_drag) {
        return;
    }
    m_value = m_options.range.fit(value);
    if (!m_editing) {
        showValue();
    }
}

void NumberField::change(double value) {
    const double before = std::exchange(m_value, m_options.range.fit(value));
    const bool wasMixed = std::exchange(m_mixed, false);
    m_unmixed = m_unmixed || wasMixed;
    showValue();
    if ((m_value != before || wasMixed) && m_onChange) {
        m_onChange(m_value);
    }
}

void NumberField::commitFrom(double before) {
    const bool unmixed = std::exchange(m_unmixed, false);
    if ((m_value != before || unmixed) && m_onCommit) {
        m_onCommit(m_value);
    }
}

void NumberField::textChanged() {
    setValid(parseNumber(text()).has_value());
}

void NumberField::textCommitted() {
    const std::optional<double> typed = parseNumber(text());
    if (m_mixed && !typed) {
        showValue(); // The dash, left as it is.
        return;
    }
    const double before = m_value;
    change(typed.value_or(m_value));
    commitFrom(before);
}

bool NumberField::cancelDrag() {
    const std::optional<Drag> drag = std::exchange(m_drag, std::nullopt);
    if (drag) {
        change(drag->value);
    }
    return drag.has_value();
}

void NumberField::enabledChanged() {
    if (!isEnabled()) {
        static_cast<void>(cancelDrag());
    }
}

core::Reply NumberField::onPointer(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        if (m_editing || down->button != platform::PointerButton::Primary) {
            return LineEditor::onIntent(event);
        }
        m_drag = Drag{.x = down->position.x, .value = m_value};
        return core::Reply::handled().capturePointer();
    }
    if (!m_drag) {
        return LineEditor::onIntent(event);
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent)) {
        const float distance = move->position.x - m_drag->x;
        m_drag->moved = m_drag->moved || std::abs(distance) >= kDragThreshold;
        if (m_drag->moved) {
            change(m_drag->value + (static_cast<double>(distance) * m_options.dragStep));
        }
        return core::Reply::handled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && up->button == platform::PointerButton::Primary) {
        const Drag drag = std::exchange(m_drag, std::nullopt).value_or(Drag{});
        m_editing = !drag.moved;
        selectAll();
        commitFrom(drag.value);
        return core::Reply::handled().releasePointer();
    }
    return core::Reply::unhandled();
}

core::Reply NumberField::onKeyboard(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (const auto* activate = std::get_if<core::Activate>(&intent);
        activate != nullptr && !activate->typed) {
        const core::Reply reply = LineEditor::onIntent(event);
        m_editing = !m_editing;
        showValue(); // Text such as "1.50001" that says the number already shown.
        selectAll();
        return reply;
    }
    if (std::holds_alternative<core::Cancel>(intent)) {
        if (cancelDrag()) {
            return core::Reply::handled();
        }
        m_editing = false;
        const core::Reply reply = LineEditor::onIntent(event);
        selectAll();
        return reply;
    }
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        const bool up = navigate->direction == core::NavigationDirection::Up;
        if (up || navigate->direction == core::NavigationDirection::Down) {
            commit();
            const double before = m_value;
            const double step =
                m_options.range.step > 0.0 ? m_options.range.step : m_options.dragStep * 10.0;
            change(up ? m_value + step : m_value - step);
            selectAll();
            commitFrom(before);
            return core::Reply::handled();
        }
    }
    const core::Reply reply = LineEditor::onIntent(event);
    m_editing = m_editing || reply.isHandled();
    return reply;
}

core::Reply NumberField::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::FocusLost>(intent)) {
        m_drag.reset();
        const core::Reply reply = LineEditor::onIntent(event);
        m_editing = false;
        showValue();
        return reply;
    }
    if (std::holds_alternative<core::PointerDown>(intent) ||
        std::holds_alternative<core::PointerMove>(intent) ||
        std::holds_alternative<core::PointerUp>(intent)) {
        return onPointer(event);
    }
    const bool key = std::holds_alternative<core::Activate>(intent) ||
                     std::holds_alternative<core::Cancel>(intent) ||
                     std::holds_alternative<core::Navigate>(intent) ||
                     std::holds_alternative<core::Edit>(intent) ||
                     std::holds_alternative<core::TextInput>(intent) ||
                     std::holds_alternative<core::ComposeText>(intent);
    return key ? onKeyboard(event) : LineEditor::onIntent(event);
}

std::optional<platform::CursorShape> NumberField::cursor(Point position) const {
    const std::optional<platform::CursorShape> shape = LineEditor::cursor(position);
    return shape && !m_editing ? platform::CursorShape::ResizeHorizontal : shape;
}

void NumberField::paint(render::Painter& painter) const {
    LineEditor::paint(painter);
    const Rect box = contentBounds();
    if (m_options.labelColor) {
        const float radius = style().cornerRadius;
        painter.fillRoundedRect(
            Rect{.origin = box.origin, .size = {.width = kStripWidth, .height = box.size.height}},
            render::CornerRadii{.topLeft = radius, .bottomLeft = radius}, *m_options.labelColor);
    }
    const float left = box.left() + style().padding.left - kLabelGap - m_label.size.width;
    painter.drawGlyphRun(
        Point{.x = left,
              .y = box.top() + ((box.size.height - m_label.size.height) / 2.0F) + m_label.baseline},
        m_label.run, style().placeholder);
}

core::AutomationInfo NumberField::automationInfo() const {
    core::AutomationInfo info = LineEditor::automationInfo();
    info.name = m_options.label;
    info.value = m_value;
    if (m_mixed) {
        info.value = std::string{kMixed};
        info.description = "mixed values";
    }
    return info;
}

Expected<std::unique_ptr<VectorField>>
VectorField::create(core::UiContext& context, const render::TextShaper& shaper,
                    platform::Clipboard* clipboard, const TextFieldStyle& style,
                    std::span<const NumberFieldOptions> parts, float spacing) {
    if (parts.empty() || !std::isfinite(spacing) || spacing < 0.0F) {
        return makeUnexpected(ErrorCode::InvalidArgument, "the vector field's parts or spacing");
    }
    auto vector = std::make_unique<VectorField>(ConstructionKey{}, context, spacing);
    vector->m_fields.reserve(parts.size());
    for (const NumberFieldOptions& part : parts) {
        Expected<std::unique_ptr<NumberField>> field =
            NumberField::create(context, shaper, clipboard, style, part);
        if (!field) {
            return std::unexpected{field.error()};
        }
        if (const Expected<void> placed =
                (*field)->setModifiers(layout::ModifierChain{}.then(layout::weight(1.0F)));
            !placed) {
            return std::unexpected{placed.error()};
        }
        (*field)->setOnChange(
            [owner = vector.get(), index = vector->m_fields.size()](double value) {
                if (owner->m_onPartChange) {
                    owner->m_onPartChange(index, value);
                }
                if (owner->m_onChange) {
                    owner->m_onChange(owner->values());
                }
            });
        (*field)->setOnCommit([owner = vector.get()](double) {
            if (owner->m_onCommit) {
                owner->m_onCommit(owner->values());
            }
        });
        vector->m_fields.push_back(&vector->addChild(std::move(*field)));
    }
    return vector;
}

VectorField::VectorField(ConstructionKey /*key*/, core::UiContext& context, float spacing)
    : LinearPanel(context, layout::Axis::Horizontal, {.spacing = spacing}) {}

std::vector<double> VectorField::values() const {
    std::vector<double> values;
    values.reserve(m_fields.size());
    for (const NumberField* field : m_fields) {
        values.push_back(field->value());
    }
    return values;
}

void VectorField::setValues(std::span<const double> values) {
    COIL_EXPECTS(values.size() == m_fields.size());
    auto value = values.begin();
    for (NumberField* field : m_fields) {
        field->setValue(*value);
        ++value;
    }
}

void VectorField::setOnChange(std::function<void(const std::vector<double>&)> onChange) {
    m_onChange = std::move(onChange);
}

void VectorField::setOnCommit(std::function<void(const std::vector<double>&)> onCommit) {
    m_onCommit = std::move(onCommit);
}

void VectorField::setOnPartChange(std::function<void(std::size_t, double)> onPartChange) {
    m_onPartChange = std::move(onPartChange);
}

void VectorField::setMixed(const std::vector<bool>& mixed) {
    COIL_EXPECTS(mixed.size() == m_fields.size());
    for (std::size_t index = 0; index < m_fields.size(); ++index) {
        m_fields.at(index)->setMixed(mixed.at(index));
    }
}

} // namespace coil::widgets
