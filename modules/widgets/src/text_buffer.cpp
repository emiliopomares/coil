#include <coil/core/intent.hpp>
#include <coil/widgets/text_buffer.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coil::widgets {

namespace {

constexpr std::size_t kMostUndo = 200;
constexpr std::uint32_t kJoiner = 0x200DU;

bool continues(char byte) {
    return (static_cast<unsigned char>(byte) & 0xC0U) == 0x80U;
}

std::size_t codePointBefore(std::string_view text, std::size_t position) {
    while (position > 0) {
        --position;
        if (!continues(text.at(position))) {
            break;
        }
    }
    return position;
}

std::size_t codePointAfter(std::string_view text, std::size_t position) {
    if (position < text.size()) {
        ++position;
    }
    while (position < text.size() && continues(text.at(position))) {
        ++position;
    }
    return position;
}

/// The code point that starts at `position`, or 0 at the end.
std::uint32_t codePointAt(std::string_view text, std::size_t position) {
    if (position >= text.size()) {
        return 0;
    }
    const auto lead = static_cast<unsigned char>(text.at(position));
    if (lead < 0x80U) {
        return lead;
    }
    std::uint32_t value = lead & 0x07U;
    if (lead < 0xF0U) {
        value = lead < 0xE0U ? lead & 0x1FU : lead & 0x0FU;
    }
    for (std::size_t next = position + 1; next < text.size() && continues(text.at(next)); ++next) {
        value = (value << 6U) | (static_cast<unsigned char>(text.at(next)) & 0x3FU);
    }
    return value;
}

enum class Kind : std::uint8_t { Space, Sign, Word };

/// Letters of any script and digits make words; so does the underscore.
Kind kindAt(std::string_view text, std::size_t position) {
    const std::uint32_t code = codePointAt(text, position);
    if (code == ' ' || code == '\t' || code == '\n' || code == 0xA0U) {
        return Kind::Space;
    }
    const bool word = code >= 0x80U || code == '_' || (code >= '0' && code <= '9') ||
                      (code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z');
    return word ? Kind::Word : Kind::Sign;
}

/// Whether the code point at `position` is the second of the two letters that make a flag.
bool endsFlag(std::string_view text, std::size_t position) {
    const auto isLetter = [text](std::size_t at) {
        const std::uint32_t code = codePointAt(text, at);
        return code >= 0x1F1E6U && code <= 0x1F1FFU;
    };
    std::size_t before = 0;
    while (position > 0 && isLetter(position)) {
        position = codePointBefore(text, position);
        before += isLetter(position) ? 1U : 0U;
    }
    return before % 2 == 1;
}

} // namespace

bool extendsCharacter(std::string_view utf8, std::size_t position) {
    if (position == 0 || position >= utf8.size()) {
        return false;
    }
    constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 9> kExtending{{
        {0x0300U, 0x036FU},
        {0x1AB0U, 0x1AFFU},
        {0x1DC0U, 0x1DFFU},
        {kJoiner, kJoiner},
        {0x20D0U, 0x20FFU},
        {0xFE00U, 0xFE0FU},
        {0xFE20U, 0xFE2FU},
        {0x1F3FBU, 0x1F3FFU},
        {0xE0020U, 0xE007FU},
    }};
    const std::uint32_t code = codePointAt(utf8, position);
    return std::ranges::any_of(
               kExtending,
               [code](const auto& range) { return code >= range.first && code <= range.second; }) ||
           codePointAt(utf8, codePointBefore(utf8, position)) == kJoiner ||
           endsFlag(utf8, position);
}

TextBuffer::TextBuffer(std::string text) {
    setText(std::move(text));
}

void TextBuffer::setText(std::string text) {
    m_state = State{.text = std::move(text), .caret = 0, .anchor = 0};
    m_state.caret = m_state.text.size();
    m_state.anchor = m_state.caret;
    m_undo.clear();
    m_redo.clear();
    m_lastChange = Change::None;
}

std::size_t TextBuffer::selectionStart() const noexcept {
    return std::min(m_state.caret, m_state.anchor);
}

std::size_t TextBuffer::selectionEnd() const noexcept {
    return std::max(m_state.caret, m_state.anchor);
}

std::string_view TextBuffer::selectedText() const {
    return std::string_view{m_state.text}.substr(selectionStart(),
                                                 selectionEnd() - selectionStart());
}

std::size_t TextBuffer::before(std::size_t position) const {
    const std::string_view text = m_state.text;
    position = codePointBefore(text, position);
    while (extendsCharacter(text, position)) {
        position = codePointBefore(text, position);
    }
    return position;
}

std::size_t TextBuffer::after(std::size_t position) const {
    const std::string_view text = m_state.text;
    position = codePointAfter(text, position);
    while (extendsCharacter(text, position)) {
        position = codePointAfter(text, position);
    }
    return position;
}

std::size_t TextBuffer::wordStart(std::size_t position) const {
    const std::string_view text = m_state.text;
    while (position > 0 && kindAt(text, before(position)) == Kind::Space) {
        position = before(position);
    }
    const Kind kind = kindAt(text, before(position));
    while (position > 0 && kindAt(text, before(position)) == kind) {
        position = before(position);
    }
    return position;
}

std::size_t TextBuffer::wordEnd(std::size_t position) const {
    const std::string_view text = m_state.text;
    while (position < text.size() && kindAt(text, position) == Kind::Space) {
        position = after(position);
    }
    const Kind kind = kindAt(text, position);
    while (position < text.size() && kindAt(text, position) == kind) {
        position = after(position);
    }
    return position;
}

void TextBuffer::moveTo(std::size_t position, bool select) {
    position = std::min(position, m_state.text.size());
    if (position < m_state.text.size() &&
        (continues(m_state.text.at(position)) || extendsCharacter(m_state.text, position))) {
        position = before(position);
    }
    m_state.caret = position;
    if (!select) {
        m_state.anchor = position;
    }
    m_lastChange = Change::None;
}

void TextBuffer::selectWord(std::size_t position) {
    moveTo(position, false);
    const std::string_view text = m_state.text;
    std::size_t start = m_state.caret;
    // Past the last character, the word is the one before it.
    if (start == text.size()) {
        start = before(start);
    }
    const Kind kind = kindAt(text, start);
    std::size_t end = start;
    while (end < text.size() && kindAt(text, end) == kind) {
        end = after(end);
    }
    while (start > 0 && kindAt(text, before(start)) == kind) {
        start = before(start);
    }
    m_state.anchor = start;
    m_state.caret = end;
}

void TextBuffer::remember(Change change) {
    m_redo.clear();
    if (change == Change::None || change != m_lastChange) {
        m_undo.push_back(m_state);
        if (m_undo.size() > kMostUndo) {
            m_undo.erase(m_undo.begin());
        }
    }
    m_lastChange = change;
}

void TextBuffer::replaceSelection(std::string_view text) {
    const std::size_t start = selectionStart();
    m_state.text.replace(start, selectionEnd() - start, text);
    m_state.caret = start + text.size();
    m_state.anchor = m_state.caret;
}

void TextBuffer::insert(std::string_view text) {
    if (text.empty() && !hasSelection()) {
        return;
    }
    const bool oneCharacter = !text.empty() && codePointAfter(text, 0) == text.size();
    const bool typing = oneCharacter && !hasSelection();
    // A word typed after a space is a step of its own.
    if (typing && m_state.caret > 0 && kindAt(text, 0) != Kind::Space &&
        kindAt(m_state.text, before(m_state.caret)) == Kind::Space) {
        m_lastChange = Change::None;
    }
    remember(typing ? Change::Typing : Change::None);
    replaceSelection(text);
}

bool TextBuffer::erase(std::size_t to, Change change) {
    if (hasSelection()) {
        change = Change::None;
    } else {
        if (to == m_state.caret) {
            return false;
        }
    }
    remember(change);
    if (!hasSelection()) {
        m_state.anchor = to;
    }
    replaceSelection({});
    return true;
}

bool TextBuffer::restore(std::vector<State>& from, std::vector<State>& to) {
    if (from.empty()) {
        return false;
    }
    to.push_back(std::exchange(m_state, std::move(from.back())));
    from.pop_back();
    m_lastChange = Change::None;
    return true;
}

bool TextBuffer::apply(core::EditAction action) {
    const std::size_t caret = m_state.caret;
    const std::size_t end = m_state.text.size();
    switch (action) {
    case core::EditAction::MoveWordLeft:
    case core::EditAction::SelectWordLeft:
        moveTo(wordStart(caret), action == core::EditAction::SelectWordLeft);
        return false;
    case core::EditAction::MoveWordRight:
    case core::EditAction::SelectWordRight:
        moveTo(wordEnd(caret), action == core::EditAction::SelectWordRight);
        return false;
    case core::EditAction::MoveLineStart:
    case core::EditAction::SelectLineStart:
        moveTo(0, action == core::EditAction::SelectLineStart);
        return false;
    case core::EditAction::MoveLineEnd:
    case core::EditAction::SelectLineEnd:
        moveTo(end, action == core::EditAction::SelectLineEnd);
        return false;
    case core::EditAction::SelectLeft:
        moveTo(before(caret), true);
        return false;
    case core::EditAction::SelectRight:
        moveTo(after(caret), true);
        return false;
    case core::EditAction::SelectAll:
        moveTo(0, false);
        moveTo(end, true);
        return false;
    case core::EditAction::DeleteLeft:
        return erase(before(caret), Change::DeletingLeft);
    case core::EditAction::DeleteRight:
        return erase(after(caret), Change::DeletingRight);
    case core::EditAction::DeleteWordLeft:
        return erase(wordStart(caret), Change::None);
    case core::EditAction::DeleteWordRight:
        return erase(wordEnd(caret), Change::None);
    case core::EditAction::Undo:
        return restore(m_undo, m_redo);
    case core::EditAction::Redo:
        return restore(m_redo, m_undo);
    case core::EditAction::MovePageUp:
    case core::EditAction::MovePageDown:
    case core::EditAction::SelectUp:
    case core::EditAction::SelectDown:
    case core::EditAction::Cut:
    case core::EditAction::Copy:
    case core::EditAction::Paste:
        return false;
    }
    return false;
}

} // namespace coil::widgets
