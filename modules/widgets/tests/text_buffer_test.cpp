// TextBuffer: where the caret may be, words, the selection, and what one undo takes back.
#include <coil/core/intent.hpp>
#include <coil/widgets/text_buffer.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace {

using coil::core::EditAction;
using coil::widgets::TextBuffer;

/// The text with `|` at the caret and, if there is a selection, `^` at its other end.
std::string shown(const TextBuffer& buffer) {
    std::string text = buffer.text();
    const std::size_t start = buffer.selectionStart();
    const std::size_t end = buffer.selectionEnd();
    const bool caretFirst = buffer.caret() == start;
    if (buffer.hasSelection()) {
        text.insert(end, caretFirst ? "^" : "|");
        text.insert(start, caretFirst ? "|" : "^");
    } else {
        text.insert(start, "|");
    }
    return text;
}

std::string after(std::string_view text, std::size_t caret, EditAction action) {
    TextBuffer buffer{std::string{text}};
    buffer.moveTo(caret, false);
    static_cast<void>(buffer.apply(action));
    return shown(buffer);
}

void type(TextBuffer& buffer, std::string_view text) {
    for (const char letter : text) {
        buffer.insert(std::string_view{&letter, 1});
    }
}

TEST(TextBuffer, WordsAreLettersOrSignsWithTheSpacesBeforeOrAfterThem) {
    EXPECT_EQ(after("one  two", 8, EditAction::MoveWordLeft), "one  |two");
    EXPECT_EQ(after("one  two", 5, EditAction::MoveWordLeft), "|one  two");
    EXPECT_EQ(after("one  two", 3, EditAction::MoveWordRight), "one  two|");
    EXPECT_EQ(after("a_1+=b", 0, EditAction::MoveWordRight), "a_1|+=b");
    EXPECT_EQ(after("a_1+=b", 3, EditAction::SelectWordRight), "a_1^+=|b");
    EXPECT_EQ(after("a\xC3\xB1o x", 0, EditAction::MoveWordRight), "a\xC3\xB1o| x");
    EXPECT_EQ(after("", 0, EditAction::MoveWordLeft), "|");
    EXPECT_EQ(after("", 0, EditAction::MoveWordRight), "|");
}

TEST(TextBuffer, DeletingTakesTheSelectionOrElseWhatTheActionNames) {
    EXPECT_EQ(after("abc", 1, EditAction::DeleteLeft), "|bc");
    EXPECT_EQ(after("abc", 1, EditAction::DeleteRight), "a|c");
    EXPECT_EQ(after("one two", 7, EditAction::DeleteWordLeft), "one |");
    EXPECT_EQ(after("one two", 0, EditAction::DeleteWordRight), "| two");
    TextBuffer buffer{"abcd"};
    buffer.moveTo(1, false);
    buffer.moveTo(3, true);
    EXPECT_EQ(buffer.selectedText(), "bc");
    EXPECT_TRUE(buffer.apply(EditAction::DeleteWordLeft));
    EXPECT_EQ(shown(buffer), "a|d");
    buffer.moveTo(0, false);
    EXPECT_FALSE(buffer.apply(EditAction::DeleteLeft)) << "nothing is there";
    buffer.moveTo(2, false);
    EXPECT_FALSE(buffer.apply(EditAction::DeleteRight));
}

TEST(TextBuffer, TheSelectionGrowsAndShrinksFromItsOtherEnd) {
    EXPECT_EQ(after("abc", 2, EditAction::SelectLeft), "a|b^c");
    EXPECT_EQ(after("abc", 2, EditAction::SelectRight), "ab^c|");
    EXPECT_EQ(after("abc", 2, EditAction::SelectLineStart), "|ab^c");
    EXPECT_EQ(after("abc", 1, EditAction::SelectLineEnd), "a^bc|");
    EXPECT_EQ(after("abc", 1, EditAction::SelectAll), "^abc|");
    TextBuffer buffer{"abc"};
    static_cast<void>(buffer.apply(EditAction::SelectLeft));
    static_cast<void>(buffer.apply(EditAction::SelectLeft));
    static_cast<void>(buffer.apply(EditAction::SelectRight));
    EXPECT_EQ(shown(buffer), "ab|c^");
    static_cast<void>(buffer.apply(EditAction::MoveLineEnd));
    EXPECT_EQ(shown(buffer), "abc|");
}

TEST(TextBuffer, ACharacterIsNeverSplit) {
    // n with a combining tilde (3 bytes), and a family joined by zero-width joiners (18 bytes).
    const std::string tilde = "n\xCC\x83";
    const std::string family =
        "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";
    TextBuffer buffer{tilde + family};
    EXPECT_EQ(buffer.before(buffer.text().size()), 3U);
    EXPECT_EQ(buffer.before(3), 0U);
    EXPECT_EQ(buffer.after(0), 3U);
    EXPECT_EQ(buffer.after(3), 21U);
    buffer.moveTo(2, false);
    EXPECT_EQ(buffer.caret(), 0U) << "inside the tilde";
    buffer.moveTo(9, false);
    EXPECT_EQ(buffer.caret(), 3U) << "inside the family";
    buffer.moveTo(100, false);
    EXPECT_TRUE(buffer.apply(EditAction::DeleteLeft));
    EXPECT_EQ(buffer.text(), tilde);
}

TEST(TextBuffer, ADoubleClickSelectsTheRunAroundIt) {
    const auto around = [](std::size_t position) {
        TextBuffer buffer{"one, two"};
        buffer.selectWord(position);
        return shown(buffer);
    };
    EXPECT_EQ(around(1), "^one|, two");
    EXPECT_EQ(around(3), "one^,| two");
    EXPECT_EQ(around(4), "one,^ |two");
    EXPECT_EQ(around(8), "one, ^two|");
    TextBuffer empty;
    empty.selectWord(0);
    EXPECT_EQ(shown(empty), "|");
}

TEST(TextBuffer, UndoTakesBackAWordOfTypingAndRedoGivesItBack) {
    TextBuffer buffer;
    type(buffer, "one two");
    EXPECT_TRUE(buffer.apply(EditAction::Undo));
    EXPECT_EQ(shown(buffer), "one |");
    EXPECT_TRUE(buffer.apply(EditAction::Undo));
    EXPECT_EQ(shown(buffer), "|");
    EXPECT_FALSE(buffer.apply(EditAction::Undo));
    EXPECT_TRUE(buffer.apply(EditAction::Redo));
    EXPECT_TRUE(buffer.apply(EditAction::Redo));
    EXPECT_EQ(shown(buffer), "one two|");
    EXPECT_FALSE(buffer.apply(EditAction::Redo));
}

TEST(TextBuffer, MovingTheCaretStartsANewUndoStep) {
    TextBuffer buffer;
    type(buffer, "ab");
    buffer.moveTo(1, false);
    type(buffer, "x");
    static_cast<void>(buffer.apply(EditAction::Undo));
    EXPECT_EQ(shown(buffer), "a|b");
    type(buffer, "y");
    EXPECT_FALSE(buffer.apply(EditAction::Redo)) << "a change forgets what was undone";
}

TEST(TextBuffer, UndoBringsBackWhatWasSelected) {
    TextBuffer buffer{"abc"};
    static_cast<void>(buffer.apply(EditAction::SelectAll));
    buffer.insert("z");
    EXPECT_EQ(shown(buffer), "z|");
    static_cast<void>(buffer.apply(EditAction::Undo));
    EXPECT_EQ(shown(buffer), "^abc|");
    buffer.setText("new");
    EXPECT_FALSE(buffer.apply(EditAction::Undo)) << "a new text has no past";
}

TEST(TextBuffer, AFlagIsOneCharacterAndTwoFlagsAreTwo) {
    // Spain and Japan: two letters of 4 bytes each.
    TextBuffer buffer{"a\xF0\x9F\x87\xAA\xF0\x9F\x87\xB8\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5"};
    EXPECT_EQ(buffer.after(0), 1U);
    EXPECT_EQ(buffer.after(1), 9U);
    EXPECT_EQ(buffer.after(9), 17U);
    EXPECT_EQ(buffer.before(17), 9U);
    EXPECT_EQ(buffer.before(9), 1U);
}

} // namespace
