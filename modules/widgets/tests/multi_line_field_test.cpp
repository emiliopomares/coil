// TextField::createMultiLine: wrapping, Enter, moving by lines, and scrolling. Each character of
// the fake font is 10 wide and 20 high; the text area is 100 wide and three lines high.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/text_field.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::Activate;
using coil::core::Edit;
using coil::core::EditAction;
using coil::core::Intent;
using coil::core::IntentRouter;
using coil::core::Navigate;
using coil::core::NavigationDirection;
using coil::core::PointerDown;
using coil::core::Scroll;
using coil::core::TextInput;
using coil::core::UiContext;
using coil::foundation::Point;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::testing::FakeTextEngine;
using coil::widgets::TextField;
using coil::widgets::TextFieldStyle;

constexpr float kLeft = 10.0F;
constexpr float kTop = 4.0F;
constexpr float kLine = 20.0F;
constexpr std::size_t kRows = 3;
constexpr float kHeight = (kLine * static_cast<float>(kRows)) + (2 * kTop);

/// A field of three lines, 100 wide, in a router.
struct Harness {
    UiContext context;
    FakeTextEngine text;
    TextFieldStyle style;
    std::unique_ptr<TextField> field;
    std::unique_ptr<IntentRouter> router;
    std::vector<std::string> changes;
    std::vector<std::string> commits;

    explicit Harness(std::string_view initial = {}) {
        style.text = {.font = text.addFont({}), .size = 20.0F, .color = Color::fromHex(0xFFU)};
        style.padding = {.left = kLeft, .top = kTop, .right = kLeft, .bottom = kTop};
        auto made = TextField::createMultiLine(context, text, nullptr, style, kRows, initial);
        EXPECT_TRUE(made.has_value());
        field = std::move(made).value_or(nullptr);
        router = std::make_unique<IntentRouter>(context, field->handle());
        field->setOnChange([this](const std::string& now) { changes.push_back(now); });
        field->setOnCommit([this](const std::string& now) { commits.push_back(now); });
        layOut();
    }

    void layOut() const {
        EXPECT_TRUE(
            coil::layout::layoutRoot(*field, {.width = 120.0F, .height = kHeight}).has_value());
    }

    void focus() const { EXPECT_TRUE(router->setFocus(field->handle()).has_value()); }

    [[nodiscard]] bool send(const Intent& intent) const {
        const bool handled = router->route(intent).isHandled();
        layOut();
        return handled;
    }

    [[nodiscard]] bool go(NavigationDirection direction) const {
        return send(Navigate{.window = {}, .direction = direction});
    }

    [[nodiscard]] bool edit(EditAction action) const {
        return send(Edit{.window = {}, .action = action});
    }

    /// Presses at `x` across the text, on line `line` as it shows.
    void pressAt(float x, std::size_t line) const {
        EXPECT_TRUE(send(PointerDown{
            .window = {},
            .position = {.x = kLeft + x, .y = kTop + (kLine * static_cast<float>(line)) + 10.0F}}));
        EXPECT_TRUE(send(coil::core::PointerUp{.window = {}}));
    }

    [[nodiscard]] std::size_t caret() const { return field->buffer().caret(); }

    [[nodiscard]] Point caretAt() const { return field->caretBounds(caret()).origin; }
};

TEST(MultiLineField, IsAsHighAsItsRows) {
    Harness h;
    EXPECT_EQ(h.field->measure(coil::layout::BoxConstraints::unbounded()).height, kHeight);
}

TEST(MultiLineField, WrapsAtItsWidthAndEnterStartsALine) {
    Harness h{"the quick brown fox"};
    EXPECT_EQ(h.field->caretBounds(10).origin, (Point{.x = kLeft, .y = kTop + kLine}))
        << "\"brown\" starts the second line";
    h.focus();
    EXPECT_TRUE(h.go(NavigationDirection::Right));
    EXPECT_TRUE(h.send(Activate{.window = {}}));
    EXPECT_EQ(h.field->text(), "the quick brown fox\n");
    EXPECT_EQ(h.changes, std::vector<std::string>{"the quick brown fox\n"});
    EXPECT_TRUE(h.commits.empty()) << "Enter does not commit with several lines";
    EXPECT_EQ(h.caretAt(), (Point{.x = kLeft, .y = kTop + (2 * kLine)}));
}

TEST(MultiLineField, UpAndDownMoveByLinesKeepingToTheirX) {
    Harness h{"abcdefgh\nab\nabcdefgh"};
    h.focus();
    h.pressAt(60.0F, 0);
    EXPECT_EQ(h.caret(), 6U);
    EXPECT_TRUE(h.go(NavigationDirection::Down));
    EXPECT_EQ(h.caret(), 11U) << "the end of the short line";
    EXPECT_TRUE(h.go(NavigationDirection::Down));
    EXPECT_EQ(h.caret(), 18U) << "back to its x";
    EXPECT_TRUE(h.go(NavigationDirection::Up));
    EXPECT_TRUE(h.go(NavigationDirection::Up));
    EXPECT_EQ(h.caret(), 6U);
    EXPECT_TRUE(h.go(NavigationDirection::Up));
    EXPECT_EQ(h.caret(), 0U) << "up from the first line goes to the start";
    EXPECT_TRUE(h.edit(EditAction::SelectDown));
    EXPECT_EQ(h.field->buffer().selectedText(), "abcdefgh\nab") << "still keeping to its x";
}

TEST(MultiLineField, HomeAndEndGoToTheEdgesOfTheLineAsItShows) {
    Harness h{"the quick brown fox"};
    h.focus();
    h.pressAt(20.0F, 1);
    EXPECT_EQ(h.caret(), 12U);
    EXPECT_TRUE(h.edit(EditAction::MoveLineEnd));
    EXPECT_EQ(h.caret(), 19U);
    EXPECT_TRUE(h.edit(EditAction::SelectLineStart));
    EXPECT_EQ(h.field->buffer().selectedText(), "brown fox");
}

TEST(MultiLineField, PageDownMovesByTheLinesThatShowAndScrollsToTheCaret) {
    Harness h{"1\n2\n3\n4\n5\n6\n7\n8\n9\n10"};
    h.focus();
    EXPECT_TRUE(h.go(NavigationDirection::Left)); // To the start, out of the selection.
    EXPECT_TRUE(h.edit(EditAction::MovePageDown));
    EXPECT_EQ(h.caret(), 6U) << "the start of the fourth line";
    const coil::foundation::Rect caret = h.field->caretBounds(h.caret());
    EXPECT_EQ(caret.bottom(), kTop + (kLine * kRows)) << "the caret's line shows at the bottom";
    EXPECT_TRUE(h.edit(EditAction::MovePageUp));
    EXPECT_EQ(h.caret(), 0U);
    EXPECT_EQ(h.caretAt().y, kTop);
}

TEST(MultiLineField, TheWheelScrollsWithoutMovingTheCaret) {
    Harness h{"1\n2\n3\n4\n5\n6\n7\n8\n9\n10"};
    EXPECT_FALSE(h.send(Scroll{.window = {}, .deltaY = 1.0F})) << "already at the top";
    EXPECT_TRUE(h.send(Scroll{.window = {}, .deltaY = -1.0F}));
    EXPECT_EQ(h.field->caretBounds(0).top(), kTop - (3 * kLine)) << "three lines a step";
    EXPECT_TRUE(h.send(Scroll{.window = {}, .deltaY = -10.0F}));
    EXPECT_EQ(h.field->caretBounds(0).top(), kTop - (7 * kLine)) << "no further than the end";
    EXPECT_EQ(h.caret(), h.field->text().size()) << "where it was put";
}

TEST(MultiLineField, KeepsLineBreaksAndTurnsTabsIntoSpaces) {
    Harness h;
    h.focus();
    EXPECT_TRUE(h.send(TextInput{.window = {}, .text = "a\tb\nc"}));
    EXPECT_EQ(h.field->text(), "a b\nc");
}

TEST(MultiLineField, ASelectionShowsOnEachLineItTakes) {
    Harness h{"ab\ncd"};
    h.focus();
    DrawList list;
    h.field->paintTree(list);
    const auto spans = std::ranges::count_if(list.commands(), [&h](const auto& command) {
        const auto* fill = std::get_if<coil::render::FillRect>(&command);
        return fill != nullptr && fill->paint == coil::render::Paint{h.style.selection};
    });
    EXPECT_EQ(spans, 2);
}

} // namespace
