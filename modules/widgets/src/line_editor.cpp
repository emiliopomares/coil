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
#include <coil/render/text_layout.hpp>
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
/// Under text being composed, and under the part being converted.
constexpr float kComposeUnderline = 1.0F;
constexpr float kConvertUnderline = 2.0F;

/// How far the wheel scrolls per step, in lines.
constexpr float kLinesPerScroll = 3.0F;

/// `text` as the widget takes it: tabs become spaces, and line breaks too unless `lines`; other
/// control characters go.
std::string cleaned(std::string_view text, bool lines) {
    std::string kept;
    for (const char byte : text) {
        const auto code = static_cast<unsigned char>(byte);
        if (byte == '\n') {
            kept += lines ? '\n' : ' ';
        } else if (byte == '\t') {
            kept += ' ';
        } else if (code >= 0x20U && code != 0x7FU) {
            kept += byte;
        }
    }
    return kept;
}

/// The start of the code point after the one at `position` in UTF-8 `text`.
std::size_t nextCodePoint(std::string_view text, std::size_t position) {
    ++position;
    while (position < text.size() &&
           (static_cast<unsigned char>(text.at(position)) & 0xC0U) == 0x80U) {
        ++position;
    }
    return position;
}

/// How many bytes of `line` (a line's text with its line break, if any) the line shows: all but
/// the line break and the spaces it ends in.
std::size_t shownLength(std::string_view line) {
    if (line.ends_with('\n')) {
        line.remove_suffix(1);
    }
    const std::size_t last = line.find_last_not_of(' ');
    return last == std::string_view::npos ? 0 : last + 1;
}

} // namespace

LineEditor::LineEditor(core::UiContext& context, const render::TextShaper& shaper,
                       platform::Clipboard* clipboard, TextFieldStyle style, std::size_t rows)
    : Widget(context)
    , m_shaper{&shaper}
    , m_clipboard{clipboard}
    , m_style{style}
    , m_rows{rows} {
    setFocusable(true);
}

Expected<render::MeasuredText> LineEditor::measured(std::string_view text) const {
    return render::measureText(*m_shaper, m_style.text.font, m_style.text.size, text);
}

Expected<render::TextLayout> LineEditor::layoutOf(std::string_view text) const {
    render::TextLayoutOptions options;
    if (isMultiLine()) {
        options.flow = render::TextFlow::Wrap;
        options.maxWidth = m_wrapWidth;
    }
    return render::layoutText(*m_shaper, m_style.text.font, m_style.text.size, text, options);
}

namespace {

/// Appends to `stops` those of `measured`, line `line` of `text` from byte `start` to `end`,
/// which it shows up to `shownEnd`.
template <typename Stop>
void addLineStops(std::vector<Stop>& stops, const render::MeasuredText& measured,
                  std::string_view text, std::size_t line, std::size_t start, std::size_t end,
                  std::size_t shownEnd) {
    // A cluster is what the font draws as one: usually a character, but a ligature holds several,
    // which then share its width evenly.
    std::vector<Stop> clusters;
    for (const render::ShapedGlyph& glyph : measured.run.glyphs) {
        const std::size_t at = start + glyph.cluster;
        if (clusters.empty() || at > clusters.back().position) {
            clusters.push_back({.position = at, .x = glyph.position.x, .line = line});
        }
    }
    clusters.push_back({.position = shownEnd, .x = measured.run.advance, .line = line});
    for (auto from = clusters.begin(); std::next(from) != clusters.end(); ++from) {
        const Stop to = *std::next(from);
        std::vector<std::size_t> inside;
        for (std::size_t at = from->position; at < to.position; at = nextCodePoint(text, at)) {
            if (!extendsCharacter(text, at)) { // Fonts may draw a mark on its own.
                inside.push_back(at);
            }
        }
        for (std::size_t index = 0; index < inside.size(); ++index) {
            const float share = static_cast<float>(index) / static_cast<float>(inside.size());
            stops.push_back(
                {.position = inside.at(index), .x = std::lerp(from->x, to.x, share), .line = line});
        }
    }
    // The spaces it ends in and its line break stand at its end; the next line's start is its.
    for (std::size_t at = shownEnd; at < end; at = nextCodePoint(text, at)) {
        if (!extendsCharacter(text, at)) {
            stops.push_back({.position = at, .x = measured.run.advance, .line = line});
        }
    }
}

} // namespace

std::vector<LineEditor::Stop> LineEditor::stopsOf(const render::TextLayout& layout,
                                                  std::string_view text) {
    std::vector<Stop> stops;
    for (std::size_t line = 0; line < layout.lines.size(); ++line) {
        const render::MeasuredText& measured = layout.lines.at(line);
        const std::size_t start = layout.starts.at(line);
        const bool last = line + 1 == layout.lines.size();
        const std::size_t end = last ? text.size() : layout.starts.at(line + 1);
        const std::size_t shownEnd = start + shownLength(text.substr(start, end - start));
        addLineStops(stops, measured, text, line, start, end, shownEnd);
        if (last) {
            stops.push_back({.position = text.size(), .x = measured.run.advance, .line = line});
        }
    }
    return stops;
}

bool LineEditor::relayout(std::string_view shown) {
    Expected<render::TextLayout> laidOut = layoutOf(shown);
    if (!laidOut) {
        return false;
    }
    m_layout = std::move(*laidOut);
    m_stops = stopsOf(m_layout, shown);
    return true;
}

Expected<void> LineEditor::showText(std::string_view text) {
    TextBuffer buffer{cleaned(text, isMultiLine())};
    Expected<render::TextLayout> laidOut = layoutOf(buffer.text());
    if (!laidOut) {
        return std::unexpected{laidOut.error()};
    }
    m_composing.clear();
    m_layout = std::move(*laidOut);
    m_stops = stopsOf(m_layout, buffer.text());
    m_buffer = std::move(buffer);
    m_committed = m_buffer.text();
    m_scrollY = 0.0F;
    touch();
    return {};
}

Expected<void> LineEditor::showPlaceholder(std::string_view placeholder) {
    Expected<render::MeasuredText> line = measured(placeholder);
    if (!line) {
        return std::unexpected{line.error()};
    }
    m_placeholder = std::move(*line);
    m_placeholderText = placeholder;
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
    // One line is centred from top to bottom; several start below the padding.
    const float top = isMultiLine() ? pad.top : 0.0F;
    const float bottom = isMultiLine() ? pad.bottom : 0.0F;
    return Rect{.origin = {.x = content.left() + pad.left, .y = content.top() + top},
                .size = {.width = std::max(content.size.width - pad.left - pad.right, 0.0F),
                         .height = std::max(content.size.height - top - bottom, 0.0F)}};
}

float LineEditor::lineHeight() const {
    return m_layout.lines.empty() ? 0.0F : m_layout.lines.front().size.height;
}

void LineEditor::touch() {
    m_touched = frameTime().value_or(platform::Clock::TimePoint{});
    m_followCaret = true;
    invalidate();
}

std::optional<platform::Clock::Duration> LineEditor::sinceTouched() const {
    const auto now = frameTime();
    return now && m_focused && isEnabled() && m_style.blink > platform::Clock::Duration::zero()
               ? std::optional{*now - m_touched}
               : std::nullopt;
}

LineEditor::Stop LineEditor::stopAt(std::size_t position) const {
    const auto stop = std::ranges::lower_bound(m_stops, position, {}, &Stop::position);
    if (stop != m_stops.end()) {
        return *stop;
    }
    return m_stops.empty() ? Stop{} : m_stops.back();
}

std::size_t LineEditor::nearestOn(std::size_t line, float x) const {
    std::optional<Stop> nearest;
    for (const Stop& stop : m_stops) {
        if (stop.line == line && (!nearest || std::abs(stop.x - x) < std::abs(nearest->x - x))) {
            nearest = stop;
        }
    }
    return nearest ? nearest->position : 0;
}

std::size_t LineEditor::positionAt(Point point) const {
    const Rect area = textArea();
    std::size_t line = 0;
    if (const float height = lineHeight(); isMultiLine() && height > 0.0F) {
        const float row = std::floor((point.y - area.top() + m_scrollY) / height);
        const auto most = static_cast<float>(m_layout.lines.size() - 1);
        line = static_cast<std::size_t>(std::clamp(row, 0.0F, most));
    }
    return nearestOn(line, point.x - area.left() + m_scroll);
}

float LineEditor::lineTop(std::size_t line) const {
    const Rect area = textArea();
    const float height = lineHeight();
    return isMultiLine() ? area.top() + (static_cast<float>(line) * height) - m_scrollY
                         : area.top() + ((area.size.height - height) / 2.0F);
}

Rect LineEditor::caretBounds(std::size_t position) const {
    const Stop stop = stopAt(position);
    return Rect{.origin = {.x = textArea().left() + stop.x - m_scroll, .y = lineTop(stop.line)},
                .size = {.width = kCaretWidth, .height = lineHeight()}};
}

void LineEditor::take(TextBuffer edited) {
    const bool changed = edited.text() != m_buffer.text();
    if (changed && !relayout(edited.text())) {
        return;
    }
    m_buffer = std::move(edited);
    touch();
    if (changed) {
        textChanged();
    }
}

void LineEditor::insert(std::string_view text) {
    if (const std::string kept = cleaned(text, isMultiLine()); !kept.empty()) {
        TextBuffer edited = m_buffer;
        edited.insert(kept);
        take(std::move(edited));
    }
}

std::string LineEditor::shownText(std::string_view composing) const {
    const std::string_view text = m_buffer.text();
    if (composing.empty()) {
        return std::string{text}; // Without a composition the selection shows.
    }
    std::string shown{text.substr(0, m_buffer.selectionStart())};
    shown += composing;
    shown += text.substr(m_buffer.selectionEnd());
    return shown;
}

std::size_t LineEditor::shownCaret() const {
    return m_composing.empty() ? m_buffer.caret() : m_buffer.selectionStart() + m_composeCursor;
}

void LineEditor::dropComposition() {
    if (!m_composing.empty() && relayout(m_buffer.text())) {
        m_composing.clear();
        touch();
    }
}

core::Reply LineEditor::onCompose(const core::ComposeText& compose) {
    std::string text = cleaned(compose.text, isMultiLine());
    if (text.empty()) {
        dropComposition();
        return core::Reply::handled();
    }
    // Offsets into text that lost characters on the way to one line no longer say where they are.
    const bool kept = text.size() == compose.text.size();
    const std::size_t cursor = kept ? std::min(compose.cursor, text.size()) : text.size();
    if (relayout(shownText(text))) {
        m_composeCursor = cursor;
        m_composeSelected = kept ? std::min(compose.selected, text.size() - cursor) : 0;
        m_composing = std::move(text);
        touch();
    }
    return core::Reply::handled();
}

std::optional<Rect> LineEditor::textInputArea() const {
    if (!m_focused || !isEnabled()) {
        return std::nullopt;
    }
    return caretBounds(m_composing.empty() ? m_buffer.caret() : m_buffer.selectionStart());
}

void LineEditor::commit() {
    if (m_buffer.text() == m_committed) {
        return;
    }
    m_committed = m_buffer.text();
    textCommitted();
}

std::ptrdiff_t LineEditor::page() const {
    const float height = lineHeight();
    const float rows = height > 0.0F ? std::floor(textArea().size.height / height) : 1.0F;
    return std::max<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(rows), 1);
}

core::Reply LineEditor::moveLines(std::ptrdiff_t lines, bool select) {
    const Stop now = stopAt(m_buffer.caret());
    const float x = m_wantedX.value_or(now.x);
    const std::ptrdiff_t line = static_cast<std::ptrdiff_t>(now.line) + lines;
    std::size_t to = 0;
    if (std::cmp_greater_equal(line, m_layout.lines.size())) {
        to = m_buffer.text().size();
    } else if (line >= 0) {
        to = nearestOn(static_cast<std::size_t>(line), x);
    }
    m_buffer.moveTo(to, select);
    touch();
    m_wantedX = x;
    return core::Reply::handled();
}

core::Reply LineEditor::moveToLineEdge(bool end, bool select) {
    const std::size_t line = stopAt(m_buffer.caret()).line;
    std::optional<std::size_t> to;
    for (const Stop& stop : m_stops) {
        if (stop.line == line && (!to || end)) {
            to = stop.position;
        }
    }
    m_buffer.moveTo(to.value_or(m_buffer.caret()), select);
    touch();
    return core::Reply::handled();
}

std::optional<core::Reply> LineEditor::onLineEdit(core::EditAction action) {
    using core::EditAction;
    switch (action) {
    case EditAction::MoveLineStart:
    case EditAction::SelectLineStart:
        return moveToLineEdge(false, action == EditAction::SelectLineStart);
    case EditAction::MoveLineEnd:
    case EditAction::SelectLineEnd:
        return moveToLineEdge(true, action == EditAction::SelectLineEnd);
    case EditAction::MovePageUp:
        return moveLines(-page(), false);
    case EditAction::MovePageDown:
        return moveLines(page(), false);
    case EditAction::SelectUp:
        return moveLines(-1, true);
    case EditAction::SelectDown:
        return moveLines(1, true);
    default:
        return std::nullopt;
    }
}

core::Reply LineEditor::onEdit(core::EditAction action) {
    if (isMultiLine()) {
        if (const std::optional<core::Reply> reply = onLineEdit(action)) {
            return *reply;
        }
    }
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
    const bool history = action == core::EditAction::Undo || action == core::EditAction::Redo;
    if (history && m_buffer.text() == m_committed) {
        // Nothing typed since the last commit: undo is the application's, e.g. of that commit.
        return core::Reply::unhandled();
    }
    TextBuffer edited = m_buffer;
    const bool applied = edited.apply(action);
    take(std::move(edited));
    return history && !applied ? core::Reply::unhandled() : core::Reply::handled();
}

core::Reply LineEditor::onPointerDown(const core::PointerDown& down) {
    if (down.button != platform::PointerButton::Primary) {
        return core::Reply::unhandled();
    }
    const std::size_t at = positionAt(down.position);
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
        dropComposition(); // The text entered is what was composed.
        insert(typed->text);
        return core::Reply::handled();
    }
    if (const auto* compose = std::get_if<core::ComposeText>(&intent)) {
        return onCompose(*compose);
    }
    if (!m_composing.empty()) {
        return core::Reply::handled(); // The input method's.
    }
    if (const auto* edit = std::get_if<core::Edit>(&intent)) {
        return onEdit(edit->action);
    }
    if (const auto* activate = std::get_if<core::Activate>(&intent)) {
        if (activate->typed) {
            return core::Reply::handled(); // The key is the space bar, and the space follows.
        }
        if (isMultiLine()) {
            insert("\n");
        } else {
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
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        return onNavigate(navigate->direction);
    }
    return core::Reply::unhandled();
}

core::Reply LineEditor::onNavigate(core::NavigationDirection direction) {
    using core::NavigationDirection;
    if (direction == NavigationDirection::Left || direction == NavigationDirection::Right) {
        const bool left = direction == NavigationDirection::Left;
        std::size_t to =
            left ? m_buffer.before(m_buffer.caret()) : m_buffer.after(m_buffer.caret());
        if (m_buffer.hasSelection()) { // To the selection's edge, which drops it.
            to = left ? m_buffer.selectionStart() : m_buffer.selectionEnd();
        }
        m_buffer.moveTo(to, false);
        touch();
        return core::Reply::handled();
    }
    if (isMultiLine() &&
        (direction == NavigationDirection::Up || direction == NavigationDirection::Down)) {
        return moveLines(direction == NavigationDirection::Up ? -1 : 1, false);
    }
    return core::Reply::unhandled();
}

namespace {

/// Whether `intent` moves the caret up or down, keeping to its x.
bool movesByLines(const core::Intent& intent) {
    if (const auto* navigate = std::get_if<core::Navigate>(&intent)) {
        return navigate->direction == core::NavigationDirection::Up ||
               navigate->direction == core::NavigationDirection::Down;
    }
    const auto* edit = std::get_if<core::Edit>(&intent);
    return edit != nullptr && (edit->action == core::EditAction::MovePageUp ||
                               edit->action == core::EditAction::MovePageDown ||
                               edit->action == core::EditAction::SelectUp ||
                               edit->action == core::EditAction::SelectDown);
}

} // namespace

core::Reply LineEditor::onIntent(const core::RoutedIntent& event) {
    const core::Intent& intent = event.intent();
    if (!movesByLines(intent)) {
        m_wantedX.reset();
    }
    if (const auto* scroll = std::get_if<core::Scroll>(&intent);
        scroll != nullptr && isMultiLine()) {
        const float most = std::max(m_layout.size.height - textArea().size.height, 0.0F);
        const float to =
            std::clamp(m_scrollY - (scroll->deltaY * lineHeight() * kLinesPerScroll), 0.0F, most);
        if (to == m_scrollY) {
            return core::Reply::unhandled(); // For whatever the field is in.
        }
        m_scrollY = to;
        invalidate();
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusGained>(intent)) {
        m_focused = true;
        selectAll(); // A press that gave the focus places the caret right after this.
        return core::Reply::handled();
    }
    if (std::holds_alternative<core::FocusLost>(intent)) {
        dropComposition();
        m_focused = false;
        m_selecting = false;
        touch();
        commit();
        return core::Reply::handled();
    }
    if (const auto* down = std::get_if<core::PointerDown>(&intent)) {
        return m_composing.empty() ? onPointerDown(*down) : core::Reply::handled();
    }
    if (const auto* move = std::get_if<core::PointerMove>(&intent);
        move != nullptr && m_selecting) {
        m_buffer.moveTo(positionAt(move->position), true);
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
    const float rows = isMultiLine() ? static_cast<float>(m_rows) : 1.0F;
    return constraints.constrain(
        Size{.width = m_style.width,
             .height = (lineHeight() * rows) + m_style.padding.top + m_style.padding.bottom});
}

void LineEditor::arrangeContent(Rect /*contentBounds*/) {
    if (const auto since = sinceTouched()) {
        requestFrameAfter(m_style.blink - (*since % m_style.blink));
    }
    if (isMultiLine()) {
        if (const float width = textArea().size.width; width != m_wrapWidth) {
            const float before = m_wrapWidth;
            m_wrapWidth = width;
            if (!relayout(shownText(m_composing))) {
                m_wrapWidth = before;
            }
        }
    }
    scrollToCaret();
}

void LineEditor::scrollToCaret() {
    const Stop caret = stopAt(shownCaret());
    if (isMultiLine()) {
        const float view = textArea().size.height;
        const float height = lineHeight();
        if (m_followCaret && m_focused) {
            const float top = static_cast<float>(caret.line) * height;
            m_scrollY = std::max(std::min(m_scrollY, top), top + height - view);
        }
        m_followCaret = false;
        m_scrollY = std::clamp(m_scrollY, 0.0F, std::max(m_layout.size.height - view, 0.0F));
        return;
    }
    const float view = textArea().size.width;
    const float most = std::max(m_layout.size.width + kCaretWidth - view, 0.0F);
    if (!m_focused) {
        m_scroll = 0.0F; // At rest the start of the text shows.
        return;
    }
    m_scroll = std::clamp(m_scroll, std::max(caret.x + kCaretWidth - view, 0.0F), caret.x);
    m_scroll = std::min(m_scroll, most);
}

std::vector<Rect> LineEditor::spansOf(std::size_t from, std::size_t to) const {
    const Stop first = stopAt(from);
    const Stop last = stopAt(to);
    std::vector<Rect> spans;
    for (std::size_t line = first.line; line <= last.line && line < m_layout.lines.size(); ++line) {
        const float left = line == first.line ? first.x : 0.0F;
        const float right = line == last.line ? last.x : m_layout.lines.at(line).run.advance;
        spans.push_back(
            Rect{.origin = {.x = textArea().left() - m_scroll + left, .y = lineTop(line)},
                 .size = {.width = right - left, .height = lineHeight()}});
    }
    return spans;
}

void LineEditor::underline(render::Painter& painter, std::size_t from, std::size_t to,
                           float thickness, render::Color ink) const {
    for (const Rect& span : spansOf(from, to)) {
        painter.fillRect(Rect{.origin = {.x = span.left(), .y = span.bottom() - thickness},
                              .size = {.width = span.size.width, .height = thickness}},
                         ink);
    }
}

void LineEditor::paintComposition(render::Painter& painter, render::Color ink) const {
    const std::size_t start = m_buffer.selectionStart();
    underline(painter, start, start + m_composing.size(), kComposeUnderline, ink);
    if (m_composeSelected > 0) {
        const std::size_t from = start + m_composeCursor;
        underline(painter, from, from + m_composeSelected, kConvertUnderline, ink);
    }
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
    if (m_focused && m_buffer.hasSelection() && m_composing.empty()) {
        for (const Rect& span : spansOf(m_buffer.selectionStart(), m_buffer.selectionEnd())) {
            painter.fillRect(span, m_style.selection);
        }
    }
    render::Color ink = m_style.text.color;
    if (!isEnabled()) {
        ink = m_style.disabledText;
    }
    const float left = area.left() - m_scroll;
    if (m_buffer.text().empty() && m_composing.empty()) {
        const float top = lineTop(0);
        painter.drawGlyphRun(Point{.x = left, .y = top + m_placeholder.baseline}, m_placeholder.run,
                             isEnabled() ? m_style.placeholder : ink);
    } else {
        for (std::size_t line = 0; line < m_layout.lines.size(); ++line) {
            const render::MeasuredText& shown = m_layout.lines.at(line);
            const float top = lineTop(line);
            if (top + shown.size.height >= area.top() && top <= area.bottom()) {
                painter.drawGlyphRun(Point{.x = left, .y = top + shown.baseline}, shown.run, ink);
            }
        }
    }
    if (!m_composing.empty()) {
        paintComposition(painter, ink);
    }
    const auto since = sinceTouched();
    if (m_focused && isEnabled() && (!since || (*since / m_style.blink) % 2 == 0)) {
        painter.fillRect(caretBounds(shownCaret()), m_style.text.color);
    }
    painter.popClip();
}

core::AutomationInfo LineEditor::automationInfo() const {
    return core::AutomationInfo{
        .role = core::AutomationRole::TextField,
        .name = m_placeholderText, // What it asks for, e.g. "Search".
        .value = m_buffer.text(),
        .state = core::AutomationState{.enabled = isEnabled(), .focused = m_focused},
        .actions = {}};
}

} // namespace coil::widgets
