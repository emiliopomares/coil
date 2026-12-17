#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/clipboard.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/text_buffer.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace coil::widgets {

using foundation::Point;
using foundation::Rect;
using foundation::Size;

namespace {

constexpr float kCaretWidth = 1.5F;

/// `text` on one line: line breaks and tabs become spaces, other control characters go.
std::string onOneLine(std::string_view text) {
    std::string line;
    for (const char byte : text) {
        const auto code = static_cast<unsigned char>(byte);
        if (byte == '\n' || byte == '\t') {
            line += ' ';
        } else if (code >= 0x20U && code != 0x7FU) {
            line += byte;
        }
    }
    return line;
}

} // namespace

LineEditor::LineEditor(core::UiContext& context, const render::TextShaper& shaper,
                       platform::Clipboard* clipboard, TextFieldStyle style)
    : Widget(context)
    , m_shaper{&shaper}
    , m_clipboard{clipboard}
    , m_style{style} {
    setFocusable(true);
}

Expected<render::MeasuredText> LineEditor::measured(std::string_view text) const {
    return render::measureText(*m_shaper, m_style.text.font, m_style.text.size, text);
}

std::vector<LineEditor::Stop> LineEditor::stopsOf(const render::MeasuredText& line,
                                                  const TextBuffer& buffer) {
    // A cluster is what the font draws as one: usually a character, but a ligature holds several,
    // which then share its width evenly.
    std::vector<Stop> clusters;
    for (const render::ShapedGlyph& glyph : line.run.glyphs) {
        if (clusters.empty() || glyph.cluster > clusters.back().position) {
            clusters.push_back({.position = glyph.cluster, .x = glyph.position.x});
        }
    }
    clusters.push_back({.position = buffer.text().size(), .x = line.run.advance});
    std::vector<Stop> stops;
    for (auto from = clusters.begin(); std::next(from) != clusters.end(); ++from) {
        const Stop to = *std::next(from);
        std::vector<std::size_t> inside;
        for (std::size_t at = from->position; at < to.position; at = buffer.after(at)) {
            if (!extendsCharacter(buffer.text(), at)) { // Fonts may draw a mark on its own.
                inside.push_back(at);
            }
        }
        for (std::size_t index = 0; index < inside.size(); ++index) {
            const float share = static_cast<float>(index) / static_cast<float>(inside.size());
            stops.push_back({.position = inside.at(index), .x = std::lerp(from->x, to.x, share)});
        }
    }
    stops.push_back(clusters.back());
    return stops;
}

Expected<void> LineEditor::showText(std::string_view text) {
    TextBuffer buffer{onOneLine(text)};
    Expected<render::MeasuredText> line = measured(buffer.text());
    if (!line) {
        return std::unexpected{line.error()};
    }
    m_line = std::move(*line);
    m_buffer = std::move(buffer);
    m_stops = stopsOf(m_line, m_buffer);
    m_committed = m_buffer.text();
    touch();
    return {};
}

Expected<void> LineEditor::showPlaceholder(std::string_view placeholder) {
    Expected<render::MeasuredText> line = measured(placeholder);
    if (!line) {
        return std::unexpected{line.error()};
    }
    m_placeholder = std::move(*line);
    touch();
    return {};
}

void LineEditor::setValid(bool valid) {
    if (valid != m_valid) {
        m_valid = valid;
        touch();
    }
}

void LineEditor::selectAll() {
    static_cast<void>(m_buffer.apply(core::EditAction::SelectAll));
    touch();
}

Rect LineEditor::textArea() const {
    const Rect content = contentBounds();
    const foundation::Insets& pad = m_style.padding;
    return Rect{.origin = {.x = content.left() + pad.left, .y = content.top()},
                .size = {.width = std::max(content.size.width - pad.left - pad.right, 0.0F),
                         .height = content.size.height}};
}

void LineEditor::touch() {
    m_touched = frameTime().value_or(platform::Clock::TimePoint{});
    invalidate();
}

std::optional<platform::Clock::Duration> LineEditor::sinceTouched() const {
    const auto now = frameTime();
    return now && m_focused && isEnabled() && m_style.blink > platform::Clock::Duration::zero()
               ? std::optional{*now - m_touched}
               : std::nullopt;
}

float LineEditor::caretX(std::size_t position) const {
    const auto stop = std::ranges::lower_bound(m_stops, position, {}, &Stop::position);
    return stop != m_stops.end() ? stop->x : m_line.size.width;
}

std::size_t LineEditor::positionAt(float x) const {
    const float inLine = x - textArea().left() + m_scroll;
    const auto nearest = std::ranges::min_element(
        m_stops, {}, [inLine](const Stop& stop) { return std::abs(stop.x - inLine); });
    return nearest != m_stops.end() ? nearest->position : 0;
}

Rect LineEditor::caretBounds(std::size_t position) const {
    const Rect area = textArea();
    const float height = m_line.size.height;
    return Rect{.origin = {.x = area.left() + caretX(position) - m_scroll,
                           .y = area.top() + ((area.size.height - height) / 2.0F)},
                .size = {.width = kCaretWidth, .height = height}};
}

void LineEditor::take(TextBuffer edited) {
    const bool changed = edited.text() != m_buffer.text();
    if (changed) {
        Expected<render::MeasuredText> line = measured(edited.text());
        if (!line) {
            return;
        }
        m_line = std::move(*line);
        m_stops = stopsOf(m_line, edited);
    }
    m_buffer = std::move(edited);
    touch();
    if (changed) {
        textChanged();
    }
}

void LineEditor::insert(std::string_view text) {
    if (const std::string line = onOneLine(text); !line.empty()) {
        TextBuffer edited = m_buffer;
        edited.insert(line);
        take(std::move(edited));
    }
}

void LineEditor::commit() {
    if (m_buffer.text() == m_committed) {
        return;
    }
    m_committed = m_buffer.text();
    textCommitted();
}

core::Reply LineEditor::onEdit(core::EditAction action) {
    const bool takes = action == core::EditAction::Cut || action == core::EditAction::Copy;
    if (takes || action == core::EditAction::Paste) {
        if (m_clipboard == nullptr) {
            return core::Reply::handled();
        }
        if (action == core::EditAction::Paste) {
            if (const Expected<std::string> text = m_clipboard->text()) {
                insert(*text);
            }
        } else if (m_buffer.hasSelection() &&
                   m_clipboard->setText(m_buffer.selectedText()).has_value() &&
                   action == core::EditAction::Cut) {
            // Only once the text is safe on the clipboard.
            return onEdit(core::EditAction::DeleteLeft);
        }
        return core::Reply::handled();
    }
    TextBuffer edited = m_buffer;
    static_cast<void>(edited.apply(action));
    take(std::move(edited));
    return core::Reply::handled();
}

core::Reply LineEditor::onPointerDown(const core::PointerDown& down) {
    if (down.button != platform::PointerButton::Primary) {
        return core::Reply::unhandled();
    }
    const std::size_t at = positionAt(down.position.x);
    m_selecting = down.clicks <= 1;
    if (down.clicks == 2) {
        m_buffer.selectWord(at);
    } else if (down.clicks > 2) {
        selectAll();
    } else {
        m_buffer.moveTo(at, down.modifiers.shift);
    }
    touch();
    return core::Reply::handled().capturePointer();
}

core::Reply LineEditor::onKey(const core::Intent& intent) {
    if (const auto* typed = std::get_if<core::TextInput>(&intent)) {
        insert(typed->text);
        return core::Reply::handled();
    }
    if (const auto* edit = std::get_if<core::Edit>(&intent)) {
        return onEdit(edit->action);
    }
    if (const auto* activate = std::get_if<core::Activate>(&intent)) {
        if (!activate->typed) { // Otherwise the key is the space bar, and the space follows.
            commit();
        }
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::Cancel>(intent)) {
        if (m_buffer.text() == m_committed) {
            return core::Reply::unhandled(); // For whatever the field is in, e.g. a dialog.
        }
        TextBuffer edited = m_buffer;
        static_cast<void>(edited.apply(core::EditAction::SelectAll));
        edited.insert(m_committed);
        take(std::move(edited));
        return core::Reply::handled();
    }
    if (const auto* navigate = std::get_if<core::Navigate>(&intent);
        navigate != nullptr && (navigate->direction == core::NavigationDirection::Left ||
                                navigate->direction == core::NavigationDirection::Right)) {
        const bool left = navigate->direction == core::NavigationDirection::Left;
        std::size_t to =
            left ? m_buffer.before(m_buffer.caret()) : m_buffer.after(m_buffer.caret());
        if (m_buffer.hasSelection()) { // To the selection's edge, which drops it.
            to = left ? m_buffer.selectionStart() : m_buffer.selectionEnd();
        }
        m_buffer.moveTo(to, false);
        touch();
        return core::Reply::handled();
    }
    return core::Reply::unhandled();
}

core::Reply LineEditor::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (std::holds_alternative<core::FocusGained>(intent)) {
        m_focused = true;
        selectAll(); // A press that gave the focus places the caret right after this.
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusLost>(intent)) {
        m_focused = false;
        m_selecting = false;
        touch();
        commit();
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        return onPointerDown(*down);
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent);
        move != nullptr && m_selecting) {
        m_buffer.moveTo(positionAt(move->position.x), true);
        touch();
        return core::Reply::handled();
    }
    if (const auto* up = std::get_if<core::PointerUp>(&intent);
        up != nullptr && up->button == platform::PointerButton::Primary) {
        m_selecting = false;
        return core::Reply::handled().releasePointer();
    }
    return onKey(intent);
}

std::optional<platform::CursorShape> LineEditor::cursor(Point /*position*/) const {
    return isEnabled() ? std::optional{platform::CursorShape::IBeam} : std::nullopt;
}

Size LineEditor::measureContent(const layout::BoxConstraints& constraints) {
    return constraints.constrain(
        Size{.width = m_style.width,
             .height = m_line.size.height + m_style.padding.top + m_style.padding.bottom});
}

void LineEditor::arrangeContent(Rect /*contentBounds*/) {
    if (const auto since = sinceTouched()) {
        requestFrameAfter(m_style.blink - (*since % m_style.blink));
    }
    const float view = textArea().size.width;
    const float caret = caretX(m_buffer.caret());
    const float most = std::max(m_line.size.width + kCaretWidth - view, 0.0F);
    if (!m_focused) {
        m_scroll = 0.0F; // At rest the start of the text shows.
        return;
    }
    m_scroll = std::clamp(m_scroll, std::max(caret + kCaretWidth - view, 0.0F), caret);
    m_scroll = std::min(m_scroll, most);
}

void LineEditor::paint(render::Painter& painter) const {
    const Rect box = contentBounds();
    const render::CornerRadii radii = render::CornerRadii::all(m_style.cornerRadius);
    painter.fillRoundedRect(box, radii, m_style.background);
    render::Color border = m_focused ? m_style.focusedBorder : m_style.border;
    if (!m_valid) {
        border = m_style.invalidBorder;
    }
    painter.strokeBorder(box, radii, 1.0F, border);
    const Rect area = textArea();
    painter.pushClip(area);
    const Rect caret = caretBounds(m_buffer.caret());
    if (m_focused && m_buffer.hasSelection()) {
        const Rect from = caretBounds(m_buffer.selectionStart());
        const float to = caretBounds(m_buffer.selectionEnd()).left();
        painter.fillRect(Rect{.origin = from.origin,
                              .size = {.width = to - from.left(), .height = from.size.height}},
                         m_style.selection);
    }
    const bool empty = m_buffer.text().empty();
    const render::MeasuredText& line = empty ? m_placeholder : m_line;
    render::Color ink = empty ? m_style.placeholder : m_style.text.color;
    if (!isEnabled()) {
        ink = m_style.disabledText;
    }
    painter.drawGlyphRun(Point{.x = area.left() - m_scroll, .y = caret.top() + line.baseline},
                         line.run, ink);
    const auto since = sinceTouched();
    if (m_focused && isEnabled() && (!since || (*since / m_style.blink) % 2 == 0)) {
        painter.fillRect(caret, m_style.text.color);
    }
    painter.popClip();
}

core::AutomationInfo LineEditor::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::TextField,
        .value = m_buffer.text(),
        .state = core::AutomationState{.enabled = isEnabled(), .focused = m_focused},
        .actions = {}};
}

} // namespace coil::widgets
