// Colours as hue, saturation and value, the picker for them, and the field that opens it.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/color_model.hpp>
#include <coil/widgets/color_picker.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/popup.hpp>
#include <coil/widgets/theme.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;
using coil::widgets::ColorField;
using coil::widgets::ColorPicker;
using coil::widgets::hexOf;
using coil::widgets::Hsv;
using coil::widgets::parseHex;
using coil::widgets::toColor;
using coil::widgets::toHsv;

TEST(ColorModel, KnowsTheHueSaturationAndValueOfColours) {
    EXPECT_EQ(toHsv(Color::fromHex(0xFF0000FFU)), (Hsv{0.0F, 1.0F, 1.0F}));
    EXPECT_EQ(toHsv(Color::fromHex(0x00FF00FFU)), (Hsv{120.0F, 1.0F, 1.0F}));
    EXPECT_EQ(toHsv(Color::fromHex(0xFF00FFFFU)), (Hsv{300.0F, 1.0F, 1.0F}));
    EXPECT_EQ(toHsv({.r = 0.5F, .g = 0.5F, .b = 0.5F}), (Hsv{0.0F, 0.0F, 0.5F}));
    EXPECT_EQ(toHsv(Color::fromHex(0x000000FFU)), (Hsv{0.0F, 0.0F, 0.0F}));
}

TEST(ColorModel, ColoursComeBackTheSame) {
    for (const char* const hex :
         {"#000000", "#FFFFFF", "#808080", "#C62828", "#2E7D32", "#1565C0", "#FF00FE", "#010203"}) {
        const Color color = parseHex(hex).value_or(Color{});
        EXPECT_EQ(hexOf(toColor(toHsv(color)), false), hex);
    }
}

TEST(ColorModel, ReadsWhatPeopleWrite) {
    const Color orange = Color::fromHex(0xFF8800FFU);
    EXPECT_EQ(parseHex("#FF8800"), orange);
    EXPECT_EQ(parseHex(" ff8800 "), orange);
    EXPECT_EQ(parseHex("#f80"), orange);
    EXPECT_EQ(parseHex("FF880080"), Color::fromHex(0xFF880080U));
    for (const char* const wrong : {"", "#", "FF88", "#GG8800", "-F8800", "0xFF88", "FF88001122"}) {
        EXPECT_FALSE(parseHex(wrong).has_value()) << wrong;
    }
}

constexpr Rect kWindow{.origin = {}, .size = {.width = 600.0F, .height = 500.0F}};

/// Types into, and drags on, what is in a window.
struct Input {
    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    coil::widgets::Theme theme{.font = engine.addFont({})};
    coil::widgets::Panel root{context};
    coil::core::IntentRouter router{context, root.handle()};

    void layOut() { EXPECT_TRUE(coil::layout::layoutRoot(root, kWindow.size).has_value()); }

    void down(Point at) {
        static_cast<void>(router.route(coil::core::PointerDown{
            .button = coil::platform::PointerButton::Primary, .position = at}));
    }

    void move(Point at) {
        static_cast<void>(router.route(coil::core::PointerMove{.position = at}));
    }

    void up(Point at) {
        static_cast<void>(router.route(coil::core::PointerUp{
            .button = coil::platform::PointerButton::Primary, .position = at}));
        layOut();
    }

    void drag(Point from, Point to) {
        down(from);
        move(to);
        up(to);
    }

    /// Types `text` over what the widget at `at` holds, and commits it.
    void type(Point at, const std::string& text) {
        drag(at, at);
        static_cast<void>(
            router.route(coil::core::Edit{.action = coil::core::EditAction::SelectAll}));
        static_cast<void>(router.route(coil::core::TextInput{.text = text}));
        static_cast<void>(router.route(coil::core::Activate{}));
        layOut();
    }
};

/// The point at a share of `area` to the right and down.
Point at(Rect area, float x, float y) {
    return {.x = area.left() + (x * area.size.width), .y = area.top() + (y * area.size.height)};
}

/// Adds the text fields in `node` to `found`.
void collectFields(const coil::core::AutomationNode& node,
                   std::vector<coil::core::AutomationNode>& found) {
    if (node.info.role == coil::core::AutomationRole::TextField) {
        found.push_back(node);
    }
    for (const coil::core::AutomationNode& child : node.children) {
        collectFields(child, found);
    }
}

/// The first text field in `widget`, or an empty node.
coil::core::AutomationNode firstField(const coil::core::Widget& widget) {
    std::vector<coil::core::AutomationNode> found;
    collectFields(widget.automationSnapshot(), found);
    return found.empty() ? coil::core::AutomationNode{} : found.front();
}

struct Picking {
    Picking() {
        auto made =
            ColorPicker::create(input.context, input.engine, nullptr,
                                input.theme.colorPickerStyle(), Color::fromHex(0xFF0000FFU), true);
        EXPECT_TRUE(made.has_value());
        picker = &input.root.addChild(std::move(made).value_or(nullptr));
        picker->setOnChange([this](Color color) { changes.push_back(hexOf(color, true)); });
        picker->setOnCommit([this](Color color) { commits.push_back(hexOf(color, true)); });
        input.layOut();
    }

    [[nodiscard]] std::string shown() const { return hexOf(picker->color(), true); }

    Input input;
    ColorPicker* picker = nullptr;
    std::vector<std::string> changes;
    std::vector<std::string> commits;
};

TEST(ColorPicker, TheAreaChoosesSaturationAndValueAndTheStripsHueAndAlpha) {
    Picking t;
    t.input.drag(at(t.picker->areaBounds(), 0.2F, 0.2F), at(t.picker->areaBounds(), 0.5F, 0.5F));
    EXPECT_EQ(t.shown(), "#804040FF");
    EXPECT_EQ(t.changes.size(), 2U) << "at the press and at the move";
    EXPECT_EQ(t.commits, (std::vector<std::string>{"#804040FF"}));
    const Point green = at(t.picker->hueBounds(), 1.0F / 3.0F, 0.5F);
    t.input.drag(green, green);
    EXPECT_EQ(t.shown(), "#408040FF");
    const Point half = at(t.picker->alphaBounds().value_or(Rect{}), 0.5F, 0.5F);
    t.input.drag(half, half);
    EXPECT_EQ(t.shown(), "#40804080");
}

TEST(ColorPicker, ADragStaysWithinTheAreaAndEscapeGoesBack) {
    Picking t;
    t.input.down(at(t.picker->areaBounds(), 0.5F, 0.5F));
    t.input.move({.x = 5000.0F, .y = 5000.0F});
    EXPECT_EQ(t.shown(), "#000000FF");
    static_cast<void>(t.input.router.route(coil::core::Cancel{}));
    EXPECT_EQ(t.shown(), "#FF0000FF");
    t.input.up({.x = 5000.0F, .y = 5000.0F});
    EXPECT_TRUE(t.commits.empty());
}

TEST(ColorPicker, AGreyKeepsTheHueItCameFrom) {
    Picking t;
    const Point blue = at(t.picker->hueBounds(), 2.0F / 3.0F, 0.5F);
    t.input.drag(blue, blue);
    t.input.drag(at(t.picker->areaBounds(), 0.0F, 0.5F), at(t.picker->areaBounds(), 0.0F, 0.5F));
    EXPECT_EQ(t.shown(), "#808080FF");
    t.input.drag(at(t.picker->areaBounds(), 0.999F, 0.0F), at(t.picker->areaBounds(), 1.0F, 0.0F));
    EXPECT_EQ(t.shown(), "#0000FFFF");
}

TEST(ColorPicker, AHexColourIsTypedAndAWrongOneIsDropped) {
    Picking t;
    const Rect field = firstField(*t.picker).bounds;
    t.input.type(at(field, 0.5F, 0.5F), "#1565C0");
    EXPECT_EQ(t.shown(), "#1565C0FF");
    EXPECT_EQ(t.commits, (std::vector<std::string>{"#1565C0FF"}));
    t.input.type(at(field, 0.5F, 0.5F), "blue");
    EXPECT_EQ(t.shown(), "#1565C0FF");
    EXPECT_EQ(t.commits.size(), 1U);
    EXPECT_EQ(firstField(*t.picker).info.value,
              coil::core::AutomationValue{std::string{"#1565C0FF"}});
}

TEST(ColorPicker, TheArrowKeysMoveAStripByAStep) {
    Picking t;
    const Point start = at(t.picker->hueBounds(), 0.5F, 0.5F);
    t.input.drag(start, start);
    const float hue = t.picker->hsv().hue;
    static_cast<void>(t.input.router.route(
        coil::core::Navigate{.direction = coil::core::NavigationDirection::Right}));
    EXPECT_NEAR(t.picker->hsv().hue, hue + 3.6F, 0.01F);
    EXPECT_EQ(t.commits.size(), 2U);
}

TEST(ColorPicker, SettingAColourCallsNobodyAndKeepsTheHueOfTheSameOne) {
    const Picking t;
    t.picker->setColor(Color::fromHex(0x80808080U));
    EXPECT_EQ(t.shown(), "#80808080");
    EXPECT_TRUE(t.changes.empty());
    t.picker->setColor(Color::fromHex(0x1565C0FFU));
    const Hsv before = t.picker->hsv();
    t.picker->setColor(Color::fromHex(0x1565C0FFU));
    EXPECT_EQ(t.picker->hsv(), before);
}

struct PickingInAPopup {
    PickingInAPopup() {
        auto made =
            ColorField::create(input.context, input.engine, nullptr, input.theme.colorFieldStyle(),
                               Color::fromHex(0xFF0000FFU), false);
        EXPECT_TRUE(made.has_value());
        auto row = coil::widgets::makeRow(input.context);
        field = &row->addChild(std::move(made).value_or(nullptr));
        input.root.addChild(std::move(row));
        popup = &input.root.addChild(field->takePopup());
        field->setOnChange([this](Color color) { changes.push_back(hexOf(color, false)); });
        input.layOut();
    }

    void click(Point at) { input.drag(at, at); }

    Input input;
    ColorField* field = nullptr;
    coil::widgets::Popup* popup = nullptr;
    std::vector<std::string> changes;
};

TEST(ColorField, AClickOpensThePickerAndAPressOutsideClosesIt) {
    PickingInAPopup t;
    EXPECT_FALSE(t.popup->boxBounds().has_value());
    t.click(at(t.field->bounds(), 0.5F, 0.5F));
    const Rect box = t.popup->boxBounds().value_or(Rect{});
    EXPECT_GT(box.top(), t.field->bounds().top());
    EXPECT_EQ(box.size.width, 220.0F + 20.0F) << "the area and the padding, not the window's width";
    EXPECT_LE(box.right(), kWindow.right());
    const auto& picker = dynamic_cast<const ColorPicker&>(t.popup->childAt(0));
    EXPECT_FALSE(picker.alphaBounds().has_value());
    t.click(at(picker.areaBounds(), 0.5F, 0.0F));
    EXPECT_EQ(t.changes, (std::vector<std::string>{"#FF8080"}));
    EXPECT_EQ(hexOf(t.field->color(), false), "#FF8080");
    EXPECT_TRUE(t.popup->isOpen());
    t.click({.x = 590.0F, .y = 490.0F});
    EXPECT_FALSE(t.popup->isOpen());
}

TEST(ColorField, TheBoxGoesWhereThereIsRoom) {
    PickingInAPopup t;
    t.popup->openAt(
        {.origin = {.x = 580.0F, .y = 460.0F}, .size = {.width = 48.0F, .height = 20.0F}});
    t.input.layOut();
    const Rect box = t.popup->boxBounds().value_or(Rect{});
    EXPECT_LE(box.right(), kWindow.right());
    EXPECT_LE(box.bottom(), 460.0F) << "above what it opened from";
    EXPECT_GE(box.top(), 0.0F);
}

TEST(ColorField, TheBoxAppearsOverSomeTime) {
    const auto motion = std::chrono::milliseconds{120};
    coil::platform::testing::FakeClock clock;
    coil::platform::FrameScheduler frames{clock, std::chrono::milliseconds{10}};
    PickingInAPopup t;
    t.input.context.setFrameScheduler(&frames);
    t.popup->openAt(t.field->bounds());
    t.input.layOut();
    EXPECT_EQ(t.popup->opacity(), 0.0F);
    EXPECT_TRUE(clock.advance(motion / 2).has_value());
    t.input.layOut();
    EXPECT_GT(t.popup->opacity(), 0.0F);
    EXPECT_LT(t.popup->opacity(), 1.0F);
    frames.frameRendered();
    EXPECT_NE(frames.waitBudget(), std::nullopt);
    EXPECT_TRUE(clock.advance(motion / 2).has_value());
    t.input.layOut();
    EXPECT_EQ(t.popup->opacity(), 1.0F);
    frames.frameRendered();
    EXPECT_EQ(frames.waitBudget(), std::nullopt);
    t.popup->openAt(t.field->bounds());
    t.input.layOut();
    EXPECT_EQ(t.popup->opacity(), 1.0F) << "it only moves";
    t.input.context.setFrameScheduler(nullptr);
}

TEST(ColorField, ThePickerCanOutliveItsField) {
    PickingInAPopup t;
    t.click(at(t.field->bounds(), 0.5F, 0.5F));
    t.input.root.removeChild(t.input.root.childAt(0));
    t.input.layOut();
    const auto& picker = dynamic_cast<const ColorPicker&>(t.popup->childAt(0));
    t.click(at(picker.areaBounds(), 0.5F, 0.0F));
    EXPECT_EQ(hexOf(picker.color(), false), "#FF8080");
    EXPECT_TRUE(t.changes.empty());
}

} // namespace
