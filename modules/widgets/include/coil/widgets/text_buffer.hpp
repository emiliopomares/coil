#pragma once

#include <coil/core/intent.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coil::widgets {

/// Text being edited: the text, a caret, a selection and what can be undone. No drawing, no
/// clipboard. Positions are byte offsets into the UTF-8 text and always at the edge of a character:
/// a code point with the marks that combine with it. A value type.
class TextBuffer {
public:
    explicit TextBuffer(std::string text = {});

    [[nodiscard]] const std::string& text() const noexcept { return m_state.text; }

    /// Replaces the text, puts the caret at its end and forgets what could be undone.
    void setText(std::string text);

    [[nodiscard]] std::size_t caret() const noexcept { return m_state.caret; }

    /// The selection, empty (at the caret) if there is none.
    [[nodiscard]] std::size_t selectionStart() const noexcept;
    [[nodiscard]] std::size_t selectionEnd() const noexcept;

    [[nodiscard]] bool hasSelection() const noexcept { return m_state.caret != m_state.anchor; }

    [[nodiscard]] std::string_view selectedText() const;

    /// Moves the caret to `position`, or the edge of a character before it. With `select` the
    /// selection grows or shrinks with it; otherwise it goes away.
    void moveTo(std::size_t position, bool select);
    /// Selects the word, or the run of spaces or signs, around `position`.
    void selectWord(std::size_t position);

    /// Puts `text` in place of the selection, or at the caret. Characters typed one after another
    /// are undone together, word by word.
    void insert(std::string_view text);
    /// Carries out `action`. Returns whether the text changed. Cut, Copy and Paste do nothing: they
    /// need a clipboard.
    bool apply(core::EditAction action);

    /// The edge of the character before or after `position`, or the text's start or end.
    [[nodiscard]] std::size_t before(std::size_t position) const;
    [[nodiscard]] std::size_t after(std::size_t position) const;

    friend bool operator==(const TextBuffer&, const TextBuffer&) = default;

private:
    struct State {
        std::string text;
        std::size_t caret = 0;
        std::size_t anchor = 0; ///< The selection's other end.

        friend bool operator==(const State&, const State&) = default;
    };

    /// What the last change was, to undo similar ones together.
    enum class Change : std::uint8_t { None, Typing, DeletingLeft, DeletingRight };

    /// The start of the word at or before `position`, and the end of the one at or after it.
    [[nodiscard]] std::size_t wordStart(std::size_t position) const;
    [[nodiscard]] std::size_t wordEnd(std::size_t position) const;
    /// Keeps the state for undo, unless `change` continues the last one.
    void remember(Change change);
    void replaceSelection(std::string_view text);
    /// Deletes the selection, or else from the caret to `to`.
    bool erase(std::size_t to, Change change);
    bool restore(std::vector<State>& from, std::vector<State>& to);

    State m_state;
    std::vector<State> m_undo;
    std::vector<State> m_redo;
    Change m_lastChange = Change::None;
};

/// Whether the code point that starts at `position` in `utf8` belongs to the character before it: a
/// combining mark, a variation selector, a skin tone, or anything around a zero-width joiner.
/// Precondition: `utf8` is valid and `position` is the start of a code point in it.
[[nodiscard]] bool extendsCharacter(std::string_view utf8, std::size_t position);

} // namespace coil::widgets
