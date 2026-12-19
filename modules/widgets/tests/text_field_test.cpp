// TextField: typing, the caret and selection by key and pointer, the clipboard, when the text is
// committed, and what is drawn. Each character of the fake font is 10 wide and 20 high.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clipboard.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/text_field.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::Activate;
using coil::core::Cancel;
using coil::core::ComposeText;
using coil::core::Edit;
using coil::core::EditAction;
using coil::core::Intent;
using coil::core::IntentRouter;
using coil::core::Navigate;
using coil::core::NavigationDirection;
using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::TextInput;
using coil::core::UiContext;
using coil::platform::PointerId;
using coil::platform::testing::FakeClipboard;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::testing::FakeTextEngine;
using coil::widgets::TextField;
using coil::widgets::TextFieldStyle;

constexpr PointerId kMouse{.value = 1};
/// The text starts here, after the padding.
constexpr float kLeft = 10.0F;

/// A field with room for 10 characters, in a router.
struct Harness {
    UiContext context;
    FakeTextEngine text;
    FakeClipboard clipboard;
    TextFieldStyle style;
    std::unique_ptr<TextField> field;
    std::unique_ptr<IntentRouter> router;
    std::vector<std::string> changes;
    std::vector<std::string> commits;
    bool handled = false; ///< The last intent sent.

    explicit Harness(std::string_view initial = {}) {
        style.text = {.font = text.addFont({}), .size = 20.0F, .color = Color::fromHex(0xFFU)};
        style.padding = {.left = kLeft, .top = 4.0F, .right = kLeft, .bottom = 4.0F};
        auto made = TextField::create(context, text, &clipboard, style, initial);
        EXPECT_TRUE(made.has_value());
        field = std::move(made).value_or(nullptr);
        router = std::make_unique<IntentRouter>(context, field->handle());
        field->setOnChange([this](const std::string& now) { changes.push_back(now); });
        field->setOnCommit([this](const std::string& now) { commits.push_back(now); });
        layOut();
    }

    void layOut() const {
        EXPECT_TRUE(
            coil::layout::layoutRoot(*field, {.width = 122.0F, .height = 28.0F}).has_value());
    }

    void focus() const { EXPECT_TRUE(router->setFocus(field->handle()).has_value()); }

    void blur() const { router->clearFocus(); }

    bool send(const Intent& intent) {
        handled = router->route(intent).isHandled();
        layOut();
        return handled;
    }

    bool edit(EditAction action) { return send(Edit{.window = {}, .action = action}); }

    bool type(std::string_view characters) {
        return send(TextInput{.window = {}, .text = std::string{characters}});
    }

    bool compose(std::string_view composed, std::size_t cursor, std::size_t converting = 0) {
        return send(ComposeText{
            .window = {}, .text = std::string{composed}, .cursor = cursor, .selected = converting});
    }

    bool go(NavigationDirection direction) {
        return send(Navigate{.window = {}, .direction = direction});
    }

    void press(float x, std::uint32_t clicks = 1, bool shift = false) {
        send(PointerDown{.window = {},
                         .pointer = kMouse,
                         .position = {.x = x, .y = 14.0F},
                         .modifiers = {.shift = shift},
                         .clicks = clicks});
    }

    void moveTo(float x) {
        send(PointerMove{.window = {}, .pointer = kMouse, .position = {.x = x, .y = 14.0F}});
    }

    void release() {
        send(PointerUp{.window = {}, .pointer = kMouse, .position = {.x = 0.0F, .y = 14.0F}});
    }

    [[nodiscard]] std::string_view selected() const { return field->buffer().selectedText(); }

    [[nodiscard]] float caretX() const {
        return field->caretBounds(field->buffer().caret()).left();
    }

    /// Whether something is drawn in `color`.
    [[nodiscard]] bool draws(Color color) const {
        DrawList list;
        field->paintTree(list);
        return std::ranges::any_of(list.commands(), [color](const auto& command) {
            return std::visit(
                [color](const auto& drawn) {
                    if constexpr (requires { drawn.paint; }) {
                        return drawn.paint == coil::render::Paint{color};
                    } else if constexpr (requires { drawn.color; }) {
                        return drawn.color == color;
                    } else {
                        return false;
                    }
                },
                command);
        });
    }
};

TEST(TextField, TypingReplacesTheSelectionAndReportsEachChange) {
    Harness h{"old"};
    h.focus();
    EXPECT_EQ(h.selected(), "old") << "taking focus selects everything";
    EXPECT_TRUE(h.type("a"));
    EXPECT_TRUE(h.type("b"));
    EXPECT_EQ(h.field->text(), "ab");
    EXPECT_EQ(h.changes, (std::vector<std::string>{"a", "ab"}));
    EXPECT_EQ(h.commits, std::vector<std::string>{});
}

/// Whether the caret is drawn.
bool showsCaret(const Harness& h) {
    DrawList list;
    h.field->paintTree(list);
    const auto caret = h.field->caretBounds(h.field->buffer().caret());
    return std::ranges::any_of(list.commands(), [&caret](const auto& command) {
        const auto* const fill = std::get_if<coil::render::FillRect>(&command);
        return fill != nullptr && fill->rect == caret;
    });
}

/// A focused, empty field with a clock, whose caret changes every 500 ms.
struct BlinkingField {
    BlinkingField() {
        h.context.setFrameScheduler(&frames);
        h.focus();
    }

    /// Renders a frame after `time`. Returns whether it shows the caret.
    bool after(std::chrono::milliseconds time) {
        EXPECT_TRUE(clock.advance(time).has_value());
        frames.frameBegins();
        h.layOut();
        const bool shown = showsCaret(h);
        frames.frameRendered();
        return shown;
    }

    coil::platform::testing::FakeClock clock;
    coil::platform::FrameScheduler frames{clock, std::chrono::milliseconds{16}};
    Harness h;
};

TEST(TextField, TheCaretBlinksUntilSomethingIsTyped) {
    using std::chrono::milliseconds;
    BlinkingField f;
    EXPECT_TRUE(f.after(milliseconds{499}));
    EXPECT_FALSE(f.after(milliseconds{1}));
    EXPECT_EQ(f.frames.waitBudget(), milliseconds{500}) << "a frame for it to come back";
    EXPECT_TRUE(f.after(milliseconds{500}));
    EXPECT_FALSE(f.after(milliseconds{600}));
    f.h.type("a");
    EXPECT_TRUE(f.after(milliseconds{20}));
}

TEST(TextField, AFieldWithoutTheFocusAsksForNoFrames) {
    using std::chrono::milliseconds;
    BlinkingField f;
    EXPECT_TRUE(f.after(milliseconds{0}));
    f.h.blur();
    EXPECT_FALSE(f.after(milliseconds{500}));
    EXPECT_EQ(f.frames.waitBudget(), std::nullopt);
}

TEST(TextField, EnterAndLosingFocusCommitWhatChanged) {
    Harness h{"1"};
    h.focus();
    EXPECT_TRUE(h.send(Activate{.window = {}}));
    EXPECT_TRUE(h.commits.empty()) << "nothing changed";
    h.type("2");
    EXPECT_TRUE(h.send(Activate{.window = {}, .typed = true}));
    EXPECT_TRUE(h.commits.empty()) << "that was the space bar, whose space comes as text";
    h.send(Activate{.window = {}});
    EXPECT_EQ(h.commits, std::vector<std::string>{"2"});
    h.type("3");
    h.blur();
    EXPECT_EQ(h.commits, (std::vector<std::string>{"2", "23"}));
    EXPECT_FALSE(h.field->isFocused());
}

TEST(TextField, EscapeGoesBackToTheCommittedText) {
    Harness h{"kept"};
    h.focus();
    h.type("x");
    EXPECT_TRUE(h.send(Cancel{.window = {}}));
    EXPECT_EQ(h.field->text(), "kept");
    EXPECT_FALSE(h.send(Cancel{.window = {}})) << "now it is for whatever is around the field";
    h.blur();
    EXPECT_TRUE(h.commits.empty());
}

TEST(TextField, ArrowsMoveTheCaretAndDropTheSelectionAtItsEdge) {
    Harness h{"abcd"};
    h.focus();
    EXPECT_TRUE(h.go(NavigationDirection::Left));
    EXPECT_EQ(h.caretX(), kLeft);
    EXPECT_TRUE(h.go(NavigationDirection::Right));
    EXPECT_EQ(h.caretX(), kLeft + 10.0F);
    EXPECT_TRUE(h.go(NavigationDirection::Left));
    EXPECT_TRUE(h.go(NavigationDirection::Left)) << "at the end the arrow is still the field's";
    EXPECT_FALSE(h.go(NavigationDirection::Down));
}

TEST(TextField, APressPlacesTheCaretAtTheNearestEdgeAndADragSelects) {
    Harness h{"abcd"};
    h.press(kLeft + 14.0F);
    EXPECT_TRUE(h.field->isFocused());
    EXPECT_EQ(h.caretX(), kLeft + 10.0F);
    EXPECT_EQ(h.selected(), "");
    h.moveTo(kLeft + 33.0F);
    EXPECT_EQ(h.selected(), "bc");
    h.moveTo(-50.0F);
    EXPECT_EQ(h.selected(), "a");
    h.release();
    h.moveTo(kLeft + 40.0F);
    EXPECT_EQ(h.selected(), "a") << "the drag is over";
    h.press(kLeft + 40.0F, 1, true);
    EXPECT_EQ(h.selected(), "bcd") << "Shift keeps the other end";
}

TEST(TextField, TwoClicksSelectAWordAndThreeEverything) {
    Harness h{"one two"};
    h.press(kLeft + 52.0F);
    h.release();
    h.press(kLeft + 52.0F, 2);
    h.moveTo(kLeft);
    EXPECT_EQ(h.selected(), "two");
    h.release();
    h.press(kLeft + 52.0F, 3);
    EXPECT_EQ(h.selected(), "one two");
}

TEST(TextField, CutCopyAndPasteUseTheClipboard) {
    Harness h{"abc"};
    h.focus();
    EXPECT_TRUE(h.edit(EditAction::Copy));
    EXPECT_EQ(h.clipboard.text().value_or("failed"), "abc");
    EXPECT_EQ(h.field->text(), "abc");
    h.edit(EditAction::Cut);
    EXPECT_EQ(h.field->text(), "");
    h.edit(EditAction::Copy);
    EXPECT_EQ(h.clipboard.text().value_or("failed"), "abc") << "nothing was selected";
    ASSERT_TRUE(h.clipboard.setText("x\r\ny\tz").has_value());
    h.edit(EditAction::Paste);
    EXPECT_EQ(h.field->text(), "x y z") << "one line";
    h.edit(EditAction::Undo);
    EXPECT_EQ(h.field->text(), "") << "pasting is one step";
}

TEST(TextField, UndoWorksOnWhatWasTypedAndThenLeavesItToTheApplication) {
    Harness h{"abc"};
    h.focus();
    EXPECT_FALSE(h.edit(EditAction::Undo)) << "nothing typed: the application's undo";
    h.type("d");
    EXPECT_TRUE(h.edit(EditAction::Undo));
    EXPECT_EQ(h.field->text(), "abc");
    EXPECT_FALSE(h.edit(EditAction::Undo)) << "back where it was committed";
    h.type("x"); // In place of the text, all selected when it took the focus.
    h.send(Activate{.window = {}});
    EXPECT_EQ(h.commits, std::vector<std::string>{"x"});
    EXPECT_FALSE(h.edit(EditAction::Undo)) << "a commit is the application's to undo";
    EXPECT_FALSE(h.edit(EditAction::Redo));
    EXPECT_EQ(h.field->text(), "x");
}

TEST(TextField, WithoutAWorkingClipboardNothingIsLost) {
    Harness h{"abc"};
    h.focus();
    h.clipboard.setUnavailable(true);
    h.edit(EditAction::Cut);
    h.edit(EditAction::Paste);
    EXPECT_EQ(h.field->text(), "abc");
    auto bare = TextField::create(h.context, h.text, nullptr, h.style, "abc");
    ASSERT_TRUE(bare.has_value());
    IntentRouter router{h.context, (*bare)->handle()};
    ASSERT_TRUE(router.setFocus((*bare)->handle()).has_value());
    EXPECT_TRUE(router.route(Edit{.window = {}, .action = EditAction::Cut}).isHandled());
    EXPECT_EQ((*bare)->text(), "abc");
}

TEST(TextField, LongTextScrollsToKeepTheCaretInView) {
    Harness h{"abcdefghijklmnopqrst"};
    EXPECT_EQ(h.field->caretBounds(0).left(), kLeft) << "at rest the start shows";
    h.focus();
    h.layOut();
    const float right = h.field->bounds().right() - kLeft;
    EXPECT_FLOAT_EQ(h.field->caretBounds(20).right(), right);
    h.edit(EditAction::MoveLineStart);
    EXPECT_EQ(h.caretX(), kLeft);
    h.edit(EditAction::MoveLineEnd);
    h.go(NavigationDirection::Left);
    EXPECT_FLOAT_EQ(h.field->caretBounds(20).right(), right) << "it moves only when it has to";
    h.blur();
    h.layOut();
    EXPECT_EQ(h.field->caretBounds(0).left(), kLeft);
}

/// The underlines drawn `thickness` high.
std::vector<coil::foundation::Rect> underlines(const Harness& h, float thickness) {
    DrawList list;
    h.field->paintTree(list);
    std::vector<coil::foundation::Rect> found;
    for (const auto& command : list.commands()) {
        if (const auto* fill = std::get_if<coil::render::FillRect>(&command);
            fill != nullptr && fill->rect.size.height == thickness) {
            found.push_back(fill->rect);
        }
    }
    return found;
}

TEST(TextField, ComposedTextShowsUnderlinedAtTheCaretUntilItIsEntered) {
    Harness h{"ab"};
    h.focus();
    h.go(NavigationDirection::Right);
    EXPECT_TRUE(h.compose("ka", 2));
    EXPECT_EQ(h.field->composition(), "ka");
    EXPECT_EQ(h.field->text(), "ab") << "not entered yet";
    EXPECT_TRUE(h.changes.empty());
    EXPECT_EQ(h.field->caretBounds(4).left(), kLeft + 40.0F) << "it shows after the text";
    const std::vector<coil::foundation::Rect> lines = underlines(h, 1.0F);
    ASSERT_EQ(lines.size(), 1U);
    EXPECT_EQ(lines.front().left(), kLeft + 20.0F);
    EXPECT_EQ(lines.front().size.width, 20.0F);

    EXPECT_TRUE(h.go(NavigationDirection::Left)) << "the input method's keys";
    EXPECT_TRUE(h.edit(EditAction::DeleteLeft));
    EXPECT_EQ(h.field->text(), "ab");
    EXPECT_EQ(h.field->composition(), "ka");

    EXPECT_TRUE(h.type("\u304B"));
    EXPECT_EQ(h.field->composition(), "");
    EXPECT_EQ(h.field->text(), "ab\u304B");
    EXPECT_EQ(h.changes, std::vector<std::string>{"ab\u304B"});
    EXPECT_TRUE(underlines(h, 1.0F).empty());
}

TEST(TextField, ThePartBeingConvertedIsUnderlinedMoreThickly) {
    Harness h;
    h.focus();
    EXPECT_TRUE(h.compose("kana", 2, 2));
    const std::vector<coil::foundation::Rect> thick = underlines(h, 2.0F);
    ASSERT_EQ(thick.size(), 1U);
    EXPECT_EQ(thick.front().left(), kLeft + 20.0F);
    EXPECT_EQ(thick.front().size.width, 20.0F);
}

TEST(TextField, ACompositionReplacesTheSelectionOnlyOnceEntered) {
    Harness h{"old"};
    h.focus();
    EXPECT_TRUE(h.draws(h.style.selection));
    EXPECT_TRUE(h.compose("x", 1));
    EXPECT_FALSE(h.draws(h.style.selection)) << "the composition shows in its place";
    EXPECT_EQ(h.field->text(), "old");
    EXPECT_TRUE(h.compose("", 0)) << "dropped, as with Escape in the input method";
    EXPECT_EQ(h.field->composition(), "");
    EXPECT_EQ(h.selected(), "old");
    EXPECT_TRUE(h.draws(h.style.selection));
}

TEST(TextField, LosingFocusDropsTheComposition) {
    Harness h{"ab"};
    h.focus();
    EXPECT_TRUE(h.compose("ka", 2));
    h.blur();
    EXPECT_EQ(h.field->composition(), "");
    EXPECT_EQ(h.field->text(), "ab");
    EXPECT_TRUE(h.commits.empty());
}

TEST(TextField, ACompositionThatCannotBeShownIsDropped) {
    Harness h;
    h.focus();
    EXPECT_TRUE(h.compose("ka", 2));
    EXPECT_TRUE(h.compose("\xFF", 1));
    EXPECT_EQ(h.field->composition(), "ka");
}

TEST(TextField, TheInputAreaIsTheCaretOrWhereTheCompositionStarts) {
    Harness h{"ab"};
    EXPECT_EQ(h.field->textInputArea(), std::nullopt) << "not focused";
    h.focus();
    h.go(NavigationDirection::Right);
    EXPECT_EQ(h.field->textInputArea(), h.field->caretBounds(2));
    EXPECT_TRUE(h.compose("kana", 4));
    EXPECT_EQ(h.field->textInputArea().value_or(coil::foundation::Rect{}).left(), kLeft + 20.0F);
}

TEST(TextField, AnEditThatCannotBeShownIsDropped) {
    Harness h{"abc"};
    h.focus();
    h.type("\xFF");
    EXPECT_EQ(h.field->text(), "abc");
    EXPECT_TRUE(h.changes.empty());
    EXPECT_FALSE(h.field->setText("\xFF").has_value());
    EXPECT_FALSE(h.field->setPlaceholder("\xFF").has_value());
    EXPECT_EQ(h.field->text(), "abc");
}

TEST(TextField, SettingTheTextIsNotAnEdit) {
    Harness h{"a"};
    h.focus();
    ASSERT_TRUE(h.field->setText("b").has_value());
    h.blur();
    EXPECT_EQ(h.field->text(), "b");
    EXPECT_TRUE(h.changes.empty());
    EXPECT_TRUE(h.commits.empty());
}

TEST(TextField, DrawsItsState) {
    Harness h;
    EXPECT_TRUE(h.draws(h.style.border));
    EXPECT_FALSE(h.draws(h.style.placeholder));
    ASSERT_TRUE(h.field->setPlaceholder("Name").has_value());
    EXPECT_TRUE(h.draws(h.style.placeholder));
    EXPECT_FALSE(h.draws(h.style.text.color)) << "no caret without focus";
    h.focus();
    EXPECT_TRUE(h.draws(h.style.text.color));
    EXPECT_TRUE(h.draws(h.style.focusedBorder));
    h.type("x");
    EXPECT_FALSE(h.draws(h.style.placeholder));
    EXPECT_FALSE(h.draws(h.style.selection));
    h.edit(EditAction::SelectAll);
    EXPECT_TRUE(h.draws(h.style.selection));
    h.field->setValid(false);
    EXPECT_TRUE(h.draws(h.style.invalidBorder));
    const coil::core::AutomationInfo info = h.field->automationSnapshot().info;
    EXPECT_EQ(info.role, coil::core::AutomationRole::TextField);
    EXPECT_EQ(info.value, coil::core::AutomationValue{std::string{"x"}});
    EXPECT_TRUE(info.state.focused);
}

TEST(TextField, TheCursorIsABeamOnlyWhereTextCanBeEdited) {
    const Harness h{"a"};
    EXPECT_EQ(h.field->cursor({}), coil::platform::CursorShape::IBeam);
    h.field->setEnabled(false);
    EXPECT_EQ(h.field->cursor({}), std::nullopt);
}

} // namespace
