// Dropdown: shows the selected option; opens a list (drawn by its popup, on top of everything)
// that selects by click or keyboard, and closes on a press outside it.
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/button.hpp>
#include <coil/widgets/dropdown.hpp>
#include <coil/widgets/label.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::Activate;
using coil::core::AutomationRole;
using coil::core::Cancel;
using coil::core::IntentRouter;
using coil::core::Navigate;
using coil::core::NavigationDirection;
using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::Scroll;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Expected;
using coil::foundation::Insets;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::Alignment;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::Paint;
using coil::render::PopClip;
using coil::render::PushClip;
using coil::render::testing::FakeTextEngine;
using coil::widgets::Button;
using coil::widgets::Dropdown;
using coil::widgets::DropdownPopup;
using coil::widgets::DropdownStyle;
using coil::widgets::TextStyle;

constexpr WindowId kWindow{.value = 1};
constexpr PointerId kMouse{.value = 1};

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

Point centre(Rect r) {
    return Point{.x = r.left() + (r.size.width / 2.0F), .y = r.top() + (r.size.height / 2.0F)};
}

/// A widget that draws nothing: the stacking root.
class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

/// A 400 x `height` root holding a "Behind" button in its bottom-right corner, a dropdown of
/// "File explorer" and "Console log" 20 DIPs in from the top-left corner (or the bottom-left one),
/// and the dropdown's popup on top. Font size 10: glyphs 5 x 10, so the dropdown is
/// 10 + 65 + 10 + 8 + 10 = 103 x 20 and the list's rows are 18 high.
struct Harness {
    explicit Harness(float height = 300.0F, bool atBottom = false) {
        const auto font = engine.addFont({});
        const TextStyle text{.font = font, .size = 10.0F, .color = Color::fromRgba8(255, 255, 255)};
        style = DropdownStyle{.text = text};
        Expected<std::unique_ptr<Button>> back =
            Button::create(context, engine, {.text = text}, "Behind");
        EXPECT_TRUE(back.has_value());
        if (back) {
            EXPECT_TRUE((*back)->setModifiers(
                ModifierChain{}.then(coil::layout::align(Alignment::bottomEnd()))));
            behind = &root.addChild(std::move(*back));
            behind->setOnClick([this] { ++behindClicks; });
        }
        Expected<std::unique_ptr<Dropdown>> made = Dropdown::create(
            context, engine, style, std::vector<std::string>{"File explorer", "Console log"});
        EXPECT_TRUE(made.has_value());
        if (made) {
            EXPECT_TRUE((*made)->setModifiers(
                ModifierChain{}
                    .then(coil::layout::padding(atBottom ? Insets{.left = 20.0F, .bottom = 20.0F}
                                                         : Insets{.left = 20.0F, .top = 20.0F}))
                    .then(coil::layout::align(atBottom ? Alignment::bottomStart()
                                                       : Alignment::topStart()))));
            dropdown = &root.addChild(std::move(*made));
            dropdown->setOnSelect([this](std::size_t index) { selections.push_back(index); });
            popup = &root.addChild(dropdown->takePopup());
        }
        relayout(Size{.width = 400.0F, .height = height});
    }

    void relayout(Size size) { EXPECT_TRUE(layoutRoot(root, size)); }

    void press(Point at) {
        static_cast<void>(router.route(PointerDown{.window = kWindow,
                                                   .pointer = kMouse,
                                                   .button = PointerButton::Primary,
                                                   .position = at}));
    }

    void release(Point at) {
        static_cast<void>(router.route(PointerUp{.window = kWindow,
                                                 .pointer = kMouse,
                                                 .button = PointerButton::Primary,
                                                 .position = at}));
    }

    void click(Point at) {
        press(at);
        release(at);
    }

    void openByClick() { click(centre(dropdown->contentBounds())); }

    /// Row `index` of the open list.
    [[nodiscard]] Rect row(std::size_t index) const {
        const std::optional<Rect> bounds = popup->rowBounds(index);
        EXPECT_TRUE(bounds.has_value());
        return bounds.value_or(Rect{});
    }

    UiContext context;
    FakeTextEngine engine;
    DropdownStyle style;
    Box root{context};
    IntentRouter router{context, root.handle()};
    Button* behind = nullptr;
    Dropdown* dropdown = nullptr;
    DropdownPopup* popup = nullptr;
    int behindClicks = 0;
    std::vector<std::size_t> selections;
};

TEST(Dropdown, IsAsWideAsTheWidestOptionPlusArrowAndPadding) {
    const Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    EXPECT_EQ(h.dropdown->contentBounds(), rect(20, 20, 103, 20));
    EXPECT_EQ(h.dropdown->selected(), 0U);
    EXPECT_FALSE(h.dropdown->isOpen());
    EXPECT_EQ(h.popup->listBounds(), std::nullopt);
}

TEST(Dropdown, AClickOpensTheListBelowItAndAClickOnARowSelectsIt) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    h.openByClick();
    ASSERT_TRUE(h.dropdown->isOpen());
    EXPECT_EQ(h.dropdown->highlighted(), std::optional<std::size_t>{0});
    // 2 rows of 18 plus 4 above and below, 2 below the dropdown.
    EXPECT_EQ(h.popup->listBounds(), std::optional<Rect>{rect(20, 42, 103, 44)});
    EXPECT_EQ(h.row(1), rect(20, 64, 103, 18));

    h.click(centre(h.row(1)));
    EXPECT_FALSE(h.dropdown->isOpen());
    EXPECT_EQ(h.dropdown->selected(), 1U);
    EXPECT_EQ(h.selections, std::vector<std::size_t>{1});
}

TEST(Dropdown, ChoosingTheSelectedOptionClosesWithoutCallingBack) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    h.openByClick();
    h.click(centre(h.row(0)));
    EXPECT_FALSE(h.dropdown->isOpen());
    EXPECT_TRUE(h.selections.empty());
}

TEST(Dropdown, AClickOnItWhileOpenClosesIt) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    h.openByClick();
    h.openByClick();
    EXPECT_FALSE(h.dropdown->isOpen());
    EXPECT_TRUE(h.selections.empty());
}

TEST(Dropdown, APressOutsideTheListClosesItAndGoesNoFurther) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    const Point behind = centre(h.behind->contentBounds());
    h.openByClick();
    h.click(behind);
    EXPECT_FALSE(h.dropdown->isOpen());
    EXPECT_EQ(h.behindClicks, 0);
    EXPECT_TRUE(h.selections.empty());
    // Closed, the popup lets clicks through.
    h.click(behind);
    EXPECT_EQ(h.behindClicks, 1);
}

TEST(Dropdown, WhileOpenNothingBehindGetsPointerInput) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    const Point behind = centre(h.behind->contentBounds());
    h.openByClick();
    EXPECT_TRUE(
        h.router.route(Scroll{.window = kWindow, .position = behind, .deltaY = 1.0F}).isHandled());
    static_cast<void>(
        h.router.route(PointerMove{.window = kWindow, .pointer = kMouse, .position = behind}));
    EXPECT_FALSE(h.behind->isHovered());
    EXPECT_TRUE(h.dropdown->isOpen());
}

TEST(Dropdown, ThePointerHighlightsTheRowUnderIt) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    h.openByClick();
    static_cast<void>(h.router.route(
        PointerMove{.window = kWindow, .pointer = kMouse, .position = centre(h.row(1))}));
    EXPECT_EQ(h.dropdown->highlighted(), std::optional<std::size_t>{1});
    // Off the rows, the highlight stays.
    static_cast<void>(h.router.route(
        PointerMove{.window = kWindow, .pointer = kMouse, .position = {.x = 300, .y = 10}}));
    EXPECT_EQ(h.dropdown->highlighted(), std::optional<std::size_t>{1});
}

TEST(Dropdown, TheKeyboardOpensMovesAndSelects) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    ASSERT_TRUE(h.router.setFocus(h.dropdown->handle()));
    EXPECT_TRUE(h.dropdown->isFocused());
    static_cast<void>(h.router.route(Activate{.window = kWindow}));
    ASSERT_TRUE(h.dropdown->isOpen());
    static_cast<void>(
        h.router.route(Navigate{.window = kWindow, .direction = NavigationDirection::Down}));
    static_cast<void>(
        h.router.route(Navigate{.window = kWindow, .direction = NavigationDirection::Down}));
    EXPECT_EQ(h.dropdown->highlighted(), std::optional<std::size_t>{1}); // stops at the last row
    static_cast<void>(
        h.router.route(Navigate{.window = kWindow, .direction = NavigationDirection::Up}));
    static_cast<void>(
        h.router.route(Navigate{.window = kWindow, .direction = NavigationDirection::Up}));
    EXPECT_EQ(h.dropdown->highlighted(), std::optional<std::size_t>{0}); // and at the first
    static_cast<void>(
        h.router.route(Navigate{.window = kWindow, .direction = NavigationDirection::Down}));
    static_cast<void>(h.router.route(Activate{.window = kWindow}));
    EXPECT_FALSE(h.dropdown->isOpen());
    EXPECT_EQ(h.selections, std::vector<std::size_t>{1});
    // Navigation leaves focus where it is while the list is open.
    static_cast<void>(h.router.route(Activate{.window = kWindow}));
    static_cast<void>(h.router.route(Navigate{.window = kWindow}));
    EXPECT_EQ(h.router.focused(), h.dropdown->handle());
}

TEST(Dropdown, CancelClosesWithoutSelecting) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    ASSERT_TRUE(h.router.setFocus(h.dropdown->handle()));
    static_cast<void>(h.router.route(Activate{.window = kWindow}));
    static_cast<void>(
        h.router.route(Navigate{.window = kWindow, .direction = NavigationDirection::Down}));
    EXPECT_TRUE(h.router.route(Cancel{.window = kWindow}).isHandled());
    EXPECT_FALSE(h.dropdown->isOpen());
    EXPECT_EQ(h.dropdown->selected(), 0U);
    EXPECT_TRUE(h.selections.empty());
    // Closed, Cancel is not its business.
    EXPECT_FALSE(h.router.route(Cancel{.window = kWindow}).isHandled());
}

TEST(Dropdown, OpensAboveWhenThereIsNoRoomBelow) {
    Harness h{100.0F, true};
    ASSERT_NE(h.dropdown, nullptr);
    EXPECT_EQ(h.dropdown->contentBounds(), rect(20, 60, 103, 20));
    h.openByClick();
    EXPECT_EQ(h.popup->listBounds(), std::optional<Rect>{rect(20, 14, 103, 44)});
}

TEST(Dropdown, SetSelectedChangesTheSelectionWithoutCallingBack) {
    const Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    h.dropdown->setSelected(1);
    EXPECT_EQ(h.dropdown->selected(), 1U);
    EXPECT_TRUE(h.selections.empty());
    EXPECT_EQ(h.dropdown->automationSnapshot().info.name, "Console log");
}

TEST(Dropdown, DrawsTheHighlightedAndSelectedRows) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    DrawList closed;
    h.popup->paintTree(closed);
    for (const auto& command : closed.commands()) { // only paintTree's clip to its bounds
        EXPECT_TRUE(std::holds_alternative<PushClip>(command) ||
                    std::holds_alternative<PopClip>(command));
    }

    h.openByClick();
    static_cast<void>(h.router.route(
        PointerMove{.window = kWindow, .pointer = kMouse, .position = centre(h.row(1))}));
    DrawList list;
    h.popup->paintTree(list);
    std::vector<FillRect> fills;
    for (const auto& command : list.commands()) {
        if (const auto* fill = std::get_if<FillRect>(&command)) {
            fills.push_back(*fill);
        }
    }
    EXPECT_EQ(fills,
              (std::vector<FillRect>{{.rect = h.row(0), .paint = Paint{h.style.selectedRow}},
                                     {.rect = h.row(1), .paint = Paint{h.style.highlightedRow}}}));
}

TEST(Dropdown, ExposesItsSelectionToAutomation) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    EXPECT_EQ(h.dropdown->automationSnapshot().info.role, AutomationRole::Button);
    EXPECT_EQ(h.dropdown->automationSnapshot().info.name, "File explorer");
    EXPECT_EQ(h.popup->automationSnapshot().info.role, AutomationRole::List);
    EXPECT_FALSE(h.popup->automationSnapshot().info.state.enabled);
    h.openByClick();
    EXPECT_TRUE(h.popup->automationSnapshot().info.state.enabled);
    h.click(centre(h.row(1)));
    EXPECT_EQ(h.dropdown->automationSnapshot().info.name, "Console log");
}

TEST(Dropdown, BothHalvesSurviveTheOtherBeingDestroyed) {
    Harness h;
    ASSERT_NE(h.dropdown, nullptr);
    h.openByClick();
    h.root.removeChild(*h.dropdown);
    h.dropdown = nullptr;
    // The popup still draws and selects with the shared state.
    h.click(centre(h.row(1)));
    EXPECT_EQ(h.popup->listBounds(), std::nullopt);
    EXPECT_EQ(h.selections, std::vector<std::size_t>{1});
}

} // namespace
