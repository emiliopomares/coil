// The widgets that hold a value: Checkbox, RadioGroup, Slider, ProgressBar, NumberField and
// VectorField. What the user does to them, and what they report.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/checkbox.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/line_editor.hpp>
#include <coil/widgets/number_field.hpp>
#include <coil/widgets/number_range.hpp>
#include <coil/widgets/slider.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using coil::core::Activate;
using coil::core::Cancel;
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
using coil::core::Widget;
using coil::foundation::ErrorCode;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::platform::CursorShape;
using coil::platform::PointerId;
using coil::render::testing::FakeTextEngine;
using coil::widgets::Checkbox;
using coil::widgets::CheckState;
using coil::widgets::CheckStyle;
using coil::widgets::NumberField;
using coil::widgets::NumberFieldOptions;
using coil::widgets::NumberRange;
using coil::widgets::parseNumber;
using coil::widgets::ProgressBar;
using coil::widgets::RadioGroup;
using coil::widgets::Slider;
using coil::widgets::TextFieldStyle;
using coil::widgets::VectorField;

constexpr PointerId kMouse{.value = 1};

/// What widgets are made with: characters 10 wide and 20 high.
struct Kit {
    UiContext context;
    FakeTextEngine text;
    coil::widgets::TextStyle textStyle{.font = text.addFont({}), .size = 20.0F, .color = {}};
};

/// Sends intents to `root`, laid out at `size`.
class Hand {
public:
    Hand(UiContext& context, Widget& root, Size size)
        : m_root{&root}
        , m_size{size}
        , m_router{context, root.handle()} {
        layOut();
    }

    bool send(const Intent& intent) {
        const bool handled = m_router.route(intent).isHandled();
        layOut();
        return handled;
    }

    void press(Point at) {
        send(PointerDown{.window = {}, .pointer = kMouse, .position = at, .modifiers = {}});
    }

    void moveTo(Point at) { send(PointerMove{.window = {}, .pointer = kMouse, .position = at}); }

    void release(Point at) { send(PointerUp{.window = {}, .pointer = kMouse, .position = at}); }

    void click(Point at) {
        press(at);
        release(at);
    }

    bool go(NavigationDirection direction) {
        return send(Navigate{.window = {}, .direction = direction});
    }

    bool type(std::string_view text) {
        return send(TextInput{.window = {}, .text = std::string{text}});
    }

    bool enter() { return send(Activate{.window = {}}); }

    bool escape() { return send(Cancel{.window = {}}); }

    void focus() { EXPECT_TRUE(m_router.setFocus(m_root->handle()).has_value()); }

    void blur() { m_router.clearFocus(); }

private:
    void layOut() { EXPECT_TRUE(coil::layout::layoutRoot(*m_root, m_size).has_value()); }

    Widget* m_root;
    Size m_size;
    IntentRouter m_router;
};

TEST(NumberRange, FitsToItsEndsAndSteps) {
    const NumberRange tens{.min = 5.0, .max = 32.0, .step = 10.0};
    EXPECT_EQ(tens.fit(-1.0), 5.0);
    EXPECT_EQ(tens.fit(14.0), 15.0) << "steps count from the minimum";
    EXPECT_EQ(tens.fit(26.0), 25.0);
    EXPECT_EQ(tens.fit(31.0), 32.0) << "the maximum is nearer than the last step";
    EXPECT_EQ(tens.fit(99.0), 32.0);
    EXPECT_EQ((NumberRange{.step = 0.5}.fit(-1.3)), -1.5);
    EXPECT_EQ(NumberRange{}.fit(1.234), 1.234);
    EXPECT_FALSE((NumberRange{.min = 2.0, .max = 1.0}.isValid()));
    EXPECT_FALSE((NumberRange{.step = -1.0}.isValid()));
    EXPECT_FALSE((NumberRange{.min = std::nan("")}.isValid()));
}

TEST(Checkbox, AClickOrAKeyChangesItAndReportsIt) {
    Kit kit;
    auto made = Checkbox::create(kit.context, kit.text, {.text = kit.textStyle}, "Snap");
    ASSERT_TRUE(made.has_value());
    Checkbox& box = **made;
    Hand hand{kit.context, box, {.width = 100.0F, .height = 24.0F}};
    std::vector<bool> changes;
    box.setOnChange([&changes](bool checked) { changes.push_back(checked); });
    hand.click({.x = 60.0F, .y = 12.0F});
    EXPECT_TRUE(box.isChecked()) << "the text belongs to the box";
    EXPECT_TRUE(hand.send(Activate{.window = {}, .typed = true}));
    EXPECT_FALSE(box.isChecked());
    hand.press({.x = 5.0F, .y = 12.0F});
    hand.release({.x = 500.0F, .y = 12.0F});
    EXPECT_EQ(changes, (std::vector<bool>{true, false})) << "released elsewhere, it is no click";
    box.setState(CheckState::Mixed);
    EXPECT_EQ(changes.size(), 2U) << "only the user's changes are reported";
    hand.enter();
    EXPECT_EQ(box.state(), CheckState::Checked);
    const coil::core::AutomationInfo info = box.automationSnapshot().info;
    EXPECT_EQ(info.role, coil::core::AutomationRole::CheckBox);
    EXPECT_EQ(info.name, "Snap");
    EXPECT_TRUE(info.state.checked);
}

TEST(Checkbox, IsAsWideAsItsBoxAndText) {
    Kit kit;
    const CheckStyle style{.text = kit.textStyle};
    const auto width = [&kit, &style](std::string text) {
        auto box = Checkbox::create(kit.context, kit.text, style, std::move(text));
        return box ? (*box)->measure({}).width : -1.0F;
    };
    EXPECT_EQ(width("abc"), style.boxSize + style.gap + 30.0F);
    EXPECT_EQ(width(""), style.boxSize);
}

/// A group of three options, each 24 high.
struct RadioHarness {
    Kit kit;
    std::unique_ptr<RadioGroup> group;
    std::vector<std::size_t> changes;

    RadioHarness() {
        const std::array<std::string, 3> options{"Add", "Multiply", "Mix"};
        auto made = RadioGroup::create(kit.context, kit.text, {.text = kit.textStyle}, options);
        EXPECT_TRUE(made.has_value());
        group = std::move(made).value_or(nullptr);
        group->setOnChange([this](std::size_t index) { changes.push_back(index); });
    }
};

TEST(RadioGroup, AClickSelectsTheOptionItStartsAndEndsOn) {
    RadioHarness h;
    Hand hand{h.kit.context, *h.group, {.width = 200.0F, .height = 72.0F}};
    EXPECT_EQ(h.group->selected(), 0U);
    hand.click({.x = 50.0F, .y = 30.0F});
    hand.click({.x = 50.0F, .y = 30.0F});
    EXPECT_EQ(h.changes, std::vector<std::size_t>{1U}) << "it was selected already";
    hand.press({.x = 50.0F, .y = 10.0F});
    hand.release({.x = 50.0F, .y = 60.0F});
    EXPECT_EQ(h.group->selected(), 1U);
    h.group->select(0);
    EXPECT_EQ(h.changes.size(), 1U);
    EXPECT_EQ(h.group->automationSnapshot().info.value,
              coil::core::AutomationValue{std::string{"Add"}});
}

TEST(RadioGroup, ArrowsMoveTheSelectionAndLeaveAtItsEnds) {
    RadioHarness h;
    Hand hand{h.kit.context, *h.group, {.width = 200.0F, .height = 72.0F}};
    hand.focus();
    EXPECT_TRUE(hand.go(NavigationDirection::Down));
    EXPECT_TRUE(hand.go(NavigationDirection::Right));
    EXPECT_FALSE(hand.go(NavigationDirection::Down));
    EXPECT_TRUE(hand.go(NavigationDirection::Up));
    EXPECT_EQ(h.changes, (std::vector<std::size_t>{1U, 2U, 1U}));
    EXPECT_EQ(RadioGroup::create(h.kit.context, h.kit.text, {}, {}).error().code(),
              ErrorCode::InvalidArgument);
}

/// A slider from 0 to 100 whose thumb travels 100 DIPs, starting at x = 7.
struct SliderHarness {
    UiContext context;
    Slider slider;
    Hand hand{context, slider, {.width = 114.0F, .height = 20.0F}};
    std::vector<double> changes;
    std::vector<double> commits;

    explicit SliderHarness(double step = 0.0)
        : slider{context, {.min = 0.0, .max = 100.0, .step = step}, 50.0} {
        slider.setOnChange([this](double value) { changes.push_back(value); });
        slider.setOnCommit([this](double value) { commits.push_back(value); });
    }
};

TEST(Slider, FollowsThePointerAndCommitsWhenItIsReleased) {
    SliderHarness h;
    EXPECT_EQ(h.slider.thumbCenter(), (Point{.x = 57.0F, .y = 10.0F}));
    h.hand.press({.x = 27.0F, .y = 10.0F});
    EXPECT_NEAR(h.slider.value(), 20.0, 1e-4);
    h.slider.setValue(90.0);
    EXPECT_NEAR(h.slider.value(), 20.0, 1e-4) << "the user has hold of it";
    h.hand.moveTo({.x = 999.0F, .y = 10.0F});
    EXPECT_EQ(h.slider.value(), 100.0);
    EXPECT_TRUE(h.commits.empty());
    h.hand.release({.x = 999.0F, .y = 10.0F});
    EXPECT_EQ(h.commits, std::vector<double>{100.0});
    EXPECT_EQ(h.changes.size(), 2U);
    h.hand.moveTo({.x = 27.0F, .y = 10.0F});
    EXPECT_EQ(h.slider.value(), 100.0);
}

TEST(Slider, EscapeAndDisablingGoBackFromADrag) {
    SliderHarness h;
    h.hand.press({.x = 27.0F, .y = 10.0F});
    EXPECT_TRUE(h.hand.escape());
    EXPECT_EQ(h.slider.value(), 50.0);
    EXPECT_FALSE(h.hand.escape());
    h.hand.release({.x = 27.0F, .y = 10.0F});
    h.hand.press({.x = 27.0F, .y = 10.0F});
    h.slider.setEnabled(false);
    EXPECT_EQ(h.slider.value(), 50.0);
    EXPECT_TRUE(h.commits.empty());
}

TEST(Slider, KeysMoveItByAStep) {
    SliderHarness free;
    free.hand.focus();
    EXPECT_TRUE(free.hand.go(NavigationDirection::Right));
    EXPECT_EQ(free.slider.value(), 51.0);
    SliderHarness h{25.0};
    h.hand.focus();
    EXPECT_TRUE(h.hand.go(NavigationDirection::Left));
    EXPECT_TRUE(h.hand.send(Edit{.window = {}, .action = EditAction::MoveLineEnd}));
    EXPECT_TRUE(h.hand.send(Edit{.window = {}, .action = EditAction::MoveLineStart}));
    EXPECT_TRUE(h.hand.go(NavigationDirection::Left)) << "still the slider's key at its end";
    EXPECT_FALSE(h.hand.go(NavigationDirection::Up));
    EXPECT_EQ(h.commits, (std::vector<double>{25.0, 100.0, 0.0}));
    EXPECT_EQ(h.changes, h.commits);
}

TEST(ProgressBar, LimitsItsFraction) {
    UiContext context;
    ProgressBar bar{context};
    bar.setFraction(1.5F);
    EXPECT_EQ(bar.fraction(), 1.0F);
    bar.setFraction(-1.0F);
    EXPECT_EQ(bar.fraction(), 0.0F);
}

/// A number field showing 1.50, where dragging 1 DIP is 0.1.
struct NumberHarness {
    Kit kit;
    std::unique_ptr<NumberField> field;
    std::unique_ptr<Hand> hand;
    std::vector<double> changes;
    std::vector<double> commits;

    explicit NumberHarness(NumberRange range = {}) {
        auto made = NumberField::create(
            kit.context, kit.text, nullptr, {.text = kit.textStyle},
            {.range = range, .value = 1.5, .dragStep = 0.1, .label = "X", .labelColor = {}});
        EXPECT_TRUE(made.has_value());
        field = std::move(made).value_or(nullptr);
        hand = std::make_unique<Hand>(kit.context, *field, Size{.width = 200.0F, .height = 28.0F});
        field->setOnChange([this](double value) { changes.push_back(value); });
        field->setOnCommit([this](double value) { commits.push_back(value); });
    }
};

constexpr Point kOnField{.x = 100.0F, .y = 14.0F};

TEST(NumberField, DraggingChangesItAndCommitsOnce) {
    const NumberHarness h;
    EXPECT_EQ(h.field->text(), "1.50");
    EXPECT_EQ(h.field->cursor(kOnField), CursorShape::ResizeHorizontal);
    h.hand->press(kOnField);
    h.hand->moveTo({.x = 102.0F, .y = 14.0F});
    EXPECT_TRUE(h.changes.empty()) << "a click may tremble";
    h.hand->moveTo({.x = 110.0F, .y = 14.0F});
    EXPECT_NEAR(h.field->value(), 2.5, 1e-9);
    EXPECT_EQ(h.field->text(), "2.50");
    h.field->setValue(9.0);
    h.hand->moveTo({.x = 85.0F, .y = 14.0F});
    EXPECT_EQ(h.field->text(), "0.00") << "no minus before a zero";
    h.hand->release({.x = 85.0F, .y = 14.0F});
    EXPECT_EQ(h.commits.size(), 1U);
    EXPECT_FALSE(h.field->isEditing());
}

TEST(NumberField, EscapeGoesBackFromADrag) {
    const NumberHarness h;
    h.hand->press(kOnField);
    h.hand->moveTo({.x = 110.0F, .y = 14.0F});
    EXPECT_TRUE(h.hand->escape());
    h.hand->release({.x = 110.0F, .y = 14.0F});
    EXPECT_EQ(h.field->value(), 1.5);
    EXPECT_TRUE(h.commits.empty());
}

TEST(NumberField, AClickEditsItAsText) {
    const NumberHarness h;
    h.hand->click(kOnField);
    EXPECT_TRUE(h.field->isEditing());
    EXPECT_EQ(h.field->buffer().selectedText(), "1.50");
    EXPECT_EQ(h.field->cursor(kOnField), CursorShape::IBeam);
    h.hand->type("2,25");
    EXPECT_TRUE(h.changes.empty()) << "not before it is committed";
    h.hand->enter();
    EXPECT_EQ(h.field->text(), "2.25");
    EXPECT_EQ(h.changes, std::vector<double>{2.25});
    EXPECT_EQ(h.commits, std::vector<double>{2.25});
    EXPECT_FALSE(h.field->isEditing());
    h.hand->click(kOnField);
    h.hand->press({.x = 0.0F, .y = 14.0F});
    EXPECT_EQ(h.field->buffer().selectedText(), "") << "a press while editing places the caret";
}

TEST(NumberField, LeavingItCommitsAndTextThatIsNoNumberIsDropped) {
    const NumberHarness h{{.min = 0.0, .max = 10.0}};
    h.hand->focus();
    h.hand->type("99");
    h.hand->blur();
    EXPECT_EQ(h.field->text(), "10.00");
    EXPECT_EQ(h.commits, std::vector<double>{10.0});
    h.hand->focus();
    h.hand->type("abc");
    h.hand->blur();
    EXPECT_EQ(h.field->text(), "10.00");
    h.hand->focus();
    h.hand->type("3");
    EXPECT_TRUE(h.hand->escape());
    EXPECT_EQ(h.field->text(), "10.00");
    EXPECT_EQ(h.commits.size(), 1U);
}

TEST(NumberField, ANumberSetWhileTypingWaitsForTheUser) {
    const NumberHarness h;
    h.hand->focus();
    h.hand->type("7");
    h.field->setValue(4.0);
    EXPECT_EQ(h.field->text(), "7");
    EXPECT_TRUE(h.hand->escape());
    h.hand->blur();
    EXPECT_EQ(h.field->text(), "4.00");
    EXPECT_TRUE(h.changes.empty());
}

TEST(NumberField, UpAndDownStepFromWhatWasTyped) {
    const NumberHarness h{{.min = 0.0, .max = 10.0, .step = 0.5}};
    h.hand->focus();
    h.hand->type("3");
    EXPECT_TRUE(h.hand->go(NavigationDirection::Up));
    EXPECT_EQ(h.field->value(), 3.5);
    EXPECT_TRUE(h.hand->go(NavigationDirection::Down));
    EXPECT_EQ(h.commits, (std::vector<double>{3.0, 3.5, 3.0}));
    const NumberHarness free;
    free.hand->focus();
    EXPECT_TRUE(free.hand->go(NavigationDirection::Up));
    EXPECT_EQ(free.field->value(), 2.5) << "ten times the drag step";
}

TEST(NumberField, RejectsOptionsThatMeanNothing) {
    Kit kit;
    const auto error = [&kit](const NumberFieldOptions& options) {
        const auto field =
            NumberField::create(kit.context, kit.text, nullptr, {.text = kit.textStyle}, options);
        return field ? std::nullopt : std::optional{field.error().code()};
    };
    EXPECT_EQ(error({}), std::nullopt);
    for (const NumberFieldOptions& options :
         {NumberFieldOptions{.range = {.min = 1.0, .max = 0.0}},
          NumberFieldOptions{.value = std::numeric_limits<double>::infinity()},
          NumberFieldOptions{.decimals = -1}, NumberFieldOptions{.dragStep = 0.0}}) {
        EXPECT_EQ(error(options), ErrorCode::InvalidArgument);
    }
}

TEST(NumberField, ReadsNumbersAsPeopleTypeThem) {
    EXPECT_EQ(parseNumber(" 1.5 "), 1.5);
    EXPECT_EQ(parseNumber("-,5"), -0.5);
    EXPECT_EQ(parseNumber("2e3"), 2000.0);
    for (const char* text :
         {"", " ", "x", "1x", "1 2", "1,2,3", "1,000.5", "inf", "nan", "1e999"}) {
        EXPECT_EQ(parseNumber(text), std::nullopt) << text;
    }
}

TEST(NumberField, MixedItShowsADashUntilItIsChangedEvenToTheSameNumber) {
    const NumberHarness h;
    h.field->setMixed(true);
    EXPECT_EQ(h.field->text(), "\u2014");
    EXPECT_EQ(h.field->automationSnapshot().info.description, "mixed values");
    h.field->setValue(1.5);
    EXPECT_EQ(h.field->text(), "\u2014") << "still mixed";
    h.hand->click(kOnField);
    h.hand->type("1.5");
    h.hand->enter();
    EXPECT_FALSE(h.field->isMixed());
    EXPECT_EQ(h.field->text(), "1.50");
    EXPECT_EQ(h.changes, std::vector<double>{1.5}) << "the same number, but now for all";
    EXPECT_EQ(h.commits, std::vector<double>{1.5});
}

TEST(NumberField, MixedTheDashLeftAsItIsChangesNothing) {
    const NumberHarness h;
    h.field->setMixed(true);
    h.hand->click(kOnField);
    h.hand->enter();
    h.hand->focus();
    h.hand->blur();
    EXPECT_TRUE(h.field->isMixed());
    EXPECT_TRUE(h.changes.empty());
    EXPECT_TRUE(h.commits.empty());
    h.hand->press(kOnField);
    h.hand->moveTo({.x = 110.0F, .y = 14.0F});
    h.hand->release({.x = 110.0F, .y = 14.0F});
    EXPECT_FALSE(h.field->isMixed()) << "a drag starts from the number underneath";
    EXPECT_NEAR(h.field->value(), 2.5, 1e-9);
    EXPECT_EQ(h.commits.size(), 1U);
}

TEST(VectorField, ReportsWhichPartChangedAndShowsMixedParts) {
    Kit kit;
    const std::array<NumberFieldOptions, 2> parts{
        NumberFieldOptions{.value = 1.0, .label = "X", .labelColor = {}},
        NumberFieldOptions{.value = 2.0, .label = "Y", .labelColor = {}}};
    auto made = VectorField::create(kit.context, kit.text, nullptr, {.text = kit.textStyle}, parts);
    ASSERT_TRUE(made.has_value());
    VectorField& vector = **made;
    Hand hand{kit.context, vector, {.width = 204.0F, .height = 28.0F}};
    vector.setMixed({false, true});
    EXPECT_FALSE(vector.field(0).isMixed());
    EXPECT_TRUE(vector.field(1).isMixed());
    std::vector<std::pair<std::size_t, double>> partsChanged;
    vector.setOnPartChange([&partsChanged](std::size_t index, double value) {
        partsChanged.emplace_back(index, value);
    });
    hand.click({.x = 150.0F, .y = 14.0F});
    hand.type("2");
    hand.enter();
    EXPECT_EQ(partsChanged, (std::vector<std::pair<std::size_t, double>>{{1, 2.0}}));
}

TEST(VectorField, ReportsAllItsNumbersWhenOneChanges) {
    Kit kit;
    const std::array<NumberFieldOptions, 2> parts{
        NumberFieldOptions{.value = 1.0, .label = "X", .labelColor = {}},
        NumberFieldOptions{.value = 2.0, .label = "Y", .labelColor = {}}};
    auto made = VectorField::create(kit.context, kit.text, nullptr, {.text = kit.textStyle}, parts);
    ASSERT_TRUE(made.has_value());
    VectorField& vector = **made;
    Hand hand{kit.context, vector, {.width = 204.0F, .height = 28.0F}};
    EXPECT_EQ(vector.field(0).bounds().size.width, vector.field(1).bounds().size.width);
    std::vector<double> changed;
    std::vector<double> committed;
    vector.setOnChange([&changed](const std::vector<double>& values) { changed = values; });
    vector.setOnCommit([&committed](const std::vector<double>& values) { committed = values; });
    hand.click({.x = 150.0F, .y = 14.0F});
    hand.type("5");
    hand.enter();
    EXPECT_EQ(changed, (std::vector<double>{1.0, 5.0}));
    EXPECT_EQ(committed, changed);
    vector.setValues(std::array{8.0, 9.0});
    EXPECT_EQ(vector.values(), (std::vector<double>{8.0, 9.0}));
    EXPECT_EQ(changed, (std::vector<double>{1.0, 5.0}));
    EXPECT_FALSE(
        VectorField::create(kit.context, kit.text, nullptr, TextFieldStyle{}, {}).has_value());
}

} // namespace
