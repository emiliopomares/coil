// Button: states, clicks from any device, never while disabled; automatable (EPIC-011 slice).
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/button.hpp>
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
using coil::core::AutomationInfo;
using coil::core::AutomationRole;
using coil::core::Cancel;
using coil::core::IntentRouter;
using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Size;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::WindowId;
using coil::render::Color;
using coil::render::DrawCommand;
using coil::render::DrawGlyphRun;
using coil::render::DrawList;
using coil::render::FillRoundedRect;
using coil::render::Paint;
using coil::render::StrokeBorder;
using coil::render::testing::FakeTextEngine;
using coil::widgets::Button;
using coil::widgets::ButtonStyle;
using coil::widgets::TextStyle;

constexpr WindowId kWindow{.value = 1};
constexpr PointerId kMouse{.value = 1};
/// The button's centre, and a point in the window outside it.
constexpr Point kInside{.x = 100.0F, .y = 50.0F};
constexpr Point kOutside{.x = 5.0F, .y = 5.0F};

/// A widget that draws nothing: the root.
class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

/// A 200 x 100 root with an "OK" button centred in it (at font size 10: 10 x 10 text plus the
/// default padding, so 42 x 26), laid out, with a router and a click counter.
struct Harness {
    Harness() {
        const auto font = engine.addFont({});
        style.text =
            TextStyle{.font = font, .size = 10.0F, .color = Color::fromRgba8(255, 255, 255)};
        Expected<std::unique_ptr<Button>> made = Button::create(context, engine, style, "OK");
        EXPECT_TRUE(made.has_value()) << "Button::create failed";
        if (made) {
            EXPECT_TRUE((*made)->setModifiers(ModifierChain{}.then(coil::layout::center())));
            button = &root.addChild(std::move(*made));
            button->setOnClick([this] { ++clicks; });
        }
        relayout();
    }

    void relayout() { EXPECT_TRUE(layoutRoot(root, Size{.width = 200.0F, .height = 100.0F})); }

    void down(Point at, PointerButton which = PointerButton::Primary) {
        static_cast<void>(router.route(
            PointerDown{.window = kWindow, .pointer = kMouse, .button = which, .position = at}));
    }

    void up(Point at, PointerButton which = PointerButton::Primary) {
        static_cast<void>(router.route(
            PointerUp{.window = kWindow, .pointer = kMouse, .button = which, .position = at}));
    }

    void move(Point at) {
        static_cast<void>(
            router.route(PointerMove{.window = kWindow, .pointer = kMouse, .position = at}));
    }

    void activate() { static_cast<void>(router.route(Activate{.window = kWindow})); }

    /// The button's background colour and whether a focus ring is drawn, from a fresh paint.
    [[nodiscard]] std::pair<std::optional<Paint>, bool> look() const {
        DrawList list;
        root.paintTree(list);
        std::optional<Paint> background;
        bool ring = false;
        for (const DrawCommand& command : list.commands()) {
            if (const auto* fill = std::get_if<FillRoundedRect>(&command)) {
                background = fill->paint;
            }
            ring = ring || std::holds_alternative<StrokeBorder>(command);
        }
        return {background, ring};
    }

    [[nodiscard]] AutomationInfo info() const { return button->automationSnapshot().info; }

    UiContext context;
    FakeTextEngine engine;
    ButtonStyle style;
    Box root{context};
    IntentRouter router{context, root.handle()};
    Button* button = nullptr;
    int clicks = 0;
};

TEST(Button, IsCompositeWithACentredLabel) {
    const Harness h;
    ASSERT_NE(h.button, nullptr);
    EXPECT_EQ(h.button->childCount(), 1U);
    EXPECT_EQ(&h.button->childAt(0), &h.button->label());
    EXPECT_EQ(h.button->label().text(), "OK");
    EXPECT_EQ(h.button->contentBounds().size, (Size{.width = 42.0F, .height = 26.0F}));
    EXPECT_EQ(h.button->label().contentBounds().origin, (Point{.x = 95.0F, .y = 45.0F}));
}

TEST(Button, DrawsItsLabelOnItsBackground) {
    const Harness h;
    DrawList list;
    h.root.paintTree(list);
    std::vector<std::size_t> order;
    for (const DrawCommand& command : list.commands()) {
        if (std::holds_alternative<FillRoundedRect>(command)) {
            order.push_back(0);
        } else if (std::holds_alternative<DrawGlyphRun>(command)) {
            order.push_back(1);
        }
    }
    EXPECT_EQ(order, (std::vector<std::size_t>{0, 1}));
}

TEST(Button, PressAndReleaseInsideClicks) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    h.down(kInside);
    EXPECT_TRUE(h.button->isPressed());
    EXPECT_EQ(h.clicks, 0);
    h.up(kInside);
    EXPECT_FALSE(h.button->isPressed());
    EXPECT_EQ(h.clicks, 1);
}

TEST(Button, ReleaseOutsideDoesNotClick) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    h.down(kInside);
    h.up(kOutside); // The button captured the pointer, so it still sees the release.
    EXPECT_FALSE(h.button->isPressed());
    EXPECT_EQ(h.clicks, 0);
}

TEST(Button, PressStartedOutsideDoesNotClick) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    h.down(kOutside);
    h.up(kInside);
    EXPECT_EQ(h.clicks, 0);
}

TEST(Button, SecondaryButtonDoesNotClick) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    h.down(kInside, PointerButton::Secondary);
    h.up(kInside, PointerButton::Secondary);
    EXPECT_FALSE(h.button->isPressed());
    EXPECT_EQ(h.clicks, 0);
}

TEST(Button, CancelEndsAPressWithoutClicking) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    ASSERT_TRUE(h.router.setFocus(h.button->handle()).has_value());
    h.down(kInside);
    static_cast<void>(h.router.route(Cancel{.window = kWindow}));
    EXPECT_FALSE(h.button->isPressed());
    h.up(kInside);
    EXPECT_EQ(h.clicks, 0);
}

TEST(Button, ActivateWhileFocusedClicks) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    h.activate(); // Not focused: nothing.
    EXPECT_EQ(h.clicks, 0);
    ASSERT_TRUE(h.router.setFocus(h.button->handle()).has_value());
    EXPECT_TRUE(h.button->isFocused());
    h.activate();
    EXPECT_EQ(h.clicks, 1);
}

TEST(Button, DisabledNeverClicks) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    ASSERT_TRUE(h.router.setFocus(h.button->handle()).has_value());
    h.button->setEnabled(false);
    EXPECT_FALSE(h.button->isFocusable());
    h.down(kInside);
    h.up(kInside);
    h.activate();
    EXPECT_EQ(h.clicks, 0);

    // Re-enabled, it clicks again.
    h.button->setEnabled(true);
    EXPECT_TRUE(h.button->isFocusable());
    h.down(kInside);
    h.up(kInside);
    EXPECT_EQ(h.clicks, 1);
}

TEST(Button, DisablingEndsAPress) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    h.down(kInside);
    h.button->setEnabled(false);
    EXPECT_FALSE(h.button->isPressed());
    h.button->setEnabled(true);
    h.up(kInside);
    EXPECT_EQ(h.clicks, 0);
}

TEST(Button, EachStateHasItsLook) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    EXPECT_EQ(h.look(), std::make_pair(std::optional<Paint>{h.style.normal}, false));

    h.move(kInside);
    EXPECT_TRUE(h.button->isHovered());
    EXPECT_EQ(h.look(), std::make_pair(std::optional<Paint>{h.style.hovered}, false));

    // Pressing also focuses it (the router focuses a focusable widget on press).
    h.down(kInside);
    EXPECT_TRUE(h.button->isFocused());
    EXPECT_EQ(h.look(), std::make_pair(std::optional<Paint>{h.style.pressed}, true));
    h.up(kInside);
    EXPECT_EQ(h.look(), std::make_pair(std::optional<Paint>{h.style.hovered}, true));

    h.move(kOutside);
    EXPECT_FALSE(h.button->isHovered());
    EXPECT_EQ(h.look(), std::make_pair(std::optional<Paint>{h.style.normal}, true));

    h.button->setEnabled(false);
    EXPECT_EQ(h.look(), std::make_pair(std::optional<Paint>{h.style.disabled}, false));
    EXPECT_EQ(h.button->label().style().color, h.style.disabledText);
}

TEST(Button, AutomationDescribesIt) {
    Harness h;
    ASSERT_NE(h.button, nullptr);
    AutomationInfo info = h.info();
    EXPECT_EQ(info.role, AutomationRole::Button);
    EXPECT_EQ(info.name, "OK");
    EXPECT_TRUE(info.state.enabled);
    EXPECT_FALSE(info.state.focused);
    EXPECT_EQ(info.actions, (std::vector<std::string>{"press"}));

    ASSERT_TRUE(h.router.setFocus(h.button->handle()).has_value());
    EXPECT_TRUE(h.info().state.focused);

    h.button->setEnabled(false);
    info = h.info();
    EXPECT_FALSE(info.state.enabled);
    EXPECT_TRUE(info.actions.empty());
}

} // namespace
