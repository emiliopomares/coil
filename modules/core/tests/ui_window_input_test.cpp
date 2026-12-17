// SPEC-0049: UiWindow input: the window's raw input becomes intents routed into its tree.
#include "capture_backend.hpp"

#include <coil/core/input_mapper.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/testing/recording_widget.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

using coil::core::Bindings;
using coil::core::FocusGained;
using coil::core::FocusLost;
using coil::core::Navigate;
using coil::core::PointerEnter;
using coil::core::PointerLeave;
using coil::core::Reply;
using coil::core::UiContext;
using coil::core::UiWindow;
using coil::core::WidgetHandle;
using coil::core::testing::addRecordingChild;
using coil::core::testing::CaptureBackend;
using coil::core::testing::Delivery;
using coil::core::testing::DeliveryLog;
using coil::core::testing::RecordingWidget;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::align;
using coil::layout::Alignment;
using coil::layout::center;
using coil::layout::ModifierChain;
using coil::platform::Clock;
using coil::platform::CursorShape;
using coil::platform::FrameScheduler;
using coil::platform::Key;
using coil::platform::KeyPressed;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::PointerMoved;
using coil::platform::PointerPressed;
using coil::platform::TextComposing;
using coil::platform::TextEntered;
using coil::platform::WindowId;
using coil::platform::WindowSize;
using coil::platform::testing::FakeClock;
using coil::platform::testing::FakeWindowSystem;

constexpr Clock::Duration kInterval = std::chrono::milliseconds{16};
constexpr PointerId kP1{.value = 1};
constexpr Point kOverA{.x = 100.0F, .y = 50.0F};

/// A delivery of `type` to `receiver`, aimed at `target`, from `pointer` (0 for keyboard intents).
Delivery delivery(std::string_view receiver, std::string_view type, const RecordingWidget& target,
                  std::uint64_t pointer = 0) {
    return Delivery{.receiver = std::string{receiver},
                    .type = type,
                    .pointer = pointer,
                    .target = target.handle()};
}

/// A 200 x 100 window whose root R holds A (centred 100 x 50) and B (top-left 20 x 20), both
/// focusable and handling every intent they log. Focus and Navigate intents are ignored by every
/// recorder (so Tab bubbles up unhandled and moves focus); hover intents too, unless `logHover`.
/// A first frame is rendered, so the tree is laid out.
struct Harness {
    explicit Harness(bool logHover = false) {
        context.setFrameScheduler(&scheduler);
        const Expected<WindowId> created = windows.createWindow(
            {.title = "w", .size = WindowSize{.width = 200, .height = 100}, .resizable = true});
        EXPECT_TRUE(created.has_value());
        if (created) {
            window = *created;
        }
        static_cast<void>(windows.pollEvents());

        auto rootWidget = std::make_unique<RecordingWidget>(context, "R", log);
        root = rootWidget.get();
        a = &addRecordingChild(*root, "A", log,
                               ModifierChain{}.then(center()).then(
                                   coil::layout::size(Size{.width = 100.0F, .height = 50.0F})));
        b = &addRecordingChild(
            *root, "B", log,
            ModifierChain{}
                .then(align(Alignment::topStart()))
                .then(coil::layout::size(Size{.width = 20.0F, .height = 20.0F})));
        for (RecordingWidget* recorder : {root, a, b}) {
            recorder->ignore<FocusGained, FocusLost, Navigate>();
            if (!logHover) {
                recorder->ignore<PointerEnter, PointerLeave>();
            }
        }
        for (RecordingWidget* child : {a, b}) {
            child->setFocusable(true);
            child->setDefaultReply(Reply::handled());
        }

        Expected<std::unique_ptr<UiWindow>> made =
            UiWindow::create(context, windows, renderer, window, std::move(rootWidget));
        EXPECT_TRUE(made.has_value());
        if (made) {
            ui = std::move(*made);
            const Expected<void> rendered = ui->renderFrame();
            EXPECT_TRUE(rendered.has_value()) << "renderFrame failed";
        }
    }

    /// A raw Tab or Enter press in this window.
    [[nodiscard]] KeyPressed press(Key key) const {
        return KeyPressed{.window = window, .key = key, .modifiers = {}, .repeat = false};
    }

    FakeClock clock;
    FakeWindowSystem windows{clock};
    CaptureBackend renderer;
    FrameScheduler scheduler{clock, kInterval};
    UiContext context;
    DeliveryLog log;
    WindowId window;
    RecordingWidget* root = nullptr;
    RecordingWidget* a = nullptr;
    RecordingWidget* b = nullptr;
    std::unique_ptr<UiWindow> ui;
};

TEST(UiWindowInput, AC1_PressReachesTheHitWidget) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.ui->handleInput(PointerPressed{
        .window = h.window, .pointer = kP1, .button = PointerButton::Primary, .position = kOverA});
    EXPECT_EQ(h.log, (DeliveryLog{delivery("A", "PointerDown", *h.a, kP1.value)}));
}

TEST(UiWindowInput, AC2_MovesProduceHover) {
    Harness h{true};
    ASSERT_NE(h.ui, nullptr);
    h.ui->handleInput(PointerMoved{.window = h.window, .pointer = kP1, .position = kOverA});
    EXPECT_EQ(h.log, (DeliveryLog{delivery("R", "PointerEnter", *h.root, kP1.value),
                                  delivery("A", "PointerEnter", *h.a, kP1.value),
                                  delivery("A", "PointerMove", *h.a, kP1.value)}));
}

TEST(UiWindowInput, AC3_TabMovesFocusAndEnterActivates) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.ui->handleInput(h.press(Key::Tab));
    EXPECT_EQ(h.ui->router().focused(), h.a->handle());
    h.ui->handleInput(h.press(Key::Tab));
    EXPECT_EQ(h.ui->router().focused(), h.b->handle());
    h.ui->handleInput(h.press(Key::Enter));
    EXPECT_EQ(h.log, (DeliveryLog{delivery("B", "Activate", *h.b)}));
}

TEST(UiWindowInput, AC4_TextReachesTheFocusedWidget) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    ASSERT_TRUE(h.ui->router().setFocus(h.a->handle()).has_value());
    h.ui->handleInput(TextEntered{.window = h.window, .text = "hi"});
    EXPECT_EQ(h.log, (DeliveryLog{delivery("A", "TextInput", *h.a)}));
}

TEST(UiWindowInput, CompositionReachesTheFocusedWidget) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    ASSERT_TRUE(h.ui->router().setFocus(h.a->handle()).has_value());
    h.ui->handleInput(TextComposing{.window = h.window, .text = "ka", .cursor = 2});
    EXPECT_EQ(h.log, (DeliveryLog{delivery("A", "ComposeText", *h.a)}));
}

TEST(UiWindowInput, AC5_OtherWindowsAreIgnored) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    const PointerPressed press{.window = WindowId{.value = h.window.value + 1},
                               .pointer = kP1,
                               .button = PointerButton::Primary,
                               .position = kOverA};
    h.ui->handleInput(press);
    EXPECT_TRUE(h.log.empty());

    // Control: the same press in this window reaches A.
    PointerPressed own = press;
    own.window = h.window;
    h.ui->handleInput(own);
    EXPECT_EQ(h.log, (DeliveryLog{delivery("A", "PointerDown", *h.a, kP1.value)}));
}

TEST(UiWindowInput, AC6_BindingsCanBeReplaced) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.ui->inputMapper().setBindings(Bindings{});
    h.ui->handleInput(h.press(Key::Tab));
    EXPECT_EQ(h.ui->router().focused(), WidgetHandle{});

    h.ui->inputMapper().setBindings(Bindings::defaults());
    h.ui->handleInput(h.press(Key::Tab));
    EXPECT_EQ(h.ui->router().focused(), h.a->handle());
}

TEST(UiWindowInput, CU11_ShowsTheTreesCursorInTheWindowOnlyOnChanges) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.a->setCursor(CursorShape::IBeam);
    const Point overRoot{.x = 180.0F, .y = 90.0F};

    h.ui->handleInput(PointerMoved{.window = h.window, .pointer = kP1, .position = kOverA});
    EXPECT_EQ(h.windows.cursor(h.window).value_or(CursorShape::Move), CursorShape::IBeam);
    h.ui->handleInput(PointerMoved{
        .window = h.window, .pointer = kP1, .position = {.x = kOverA.x + 1.0F, .y = kOverA.y}});
    EXPECT_EQ(h.windows.cursorChanges(h.window).value_or(-1), 1); // Unchanged: not asked again.

    h.ui->handleInput(PointerMoved{.window = h.window, .pointer = kP1, .position = overRoot});
    EXPECT_EQ(h.windows.cursor(h.window).value_or(CursorShape::Move), CursorShape::Arrow);
    EXPECT_EQ(h.windows.cursorChanges(h.window).value_or(-1), 2);
}

TEST(UiWindowInput, CU12_InputOfOtherWindowsLeavesTheCursorAlone) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    h.a->setCursor(CursorShape::IBeam);
    h.ui->handleInput(PointerMoved{
        .window = WindowId{.value = h.window.value + 1}, .pointer = kP1, .position = kOverA});
    EXPECT_EQ(h.windows.cursorChanges(h.window).value_or(-1), 0);
}

/// A focusable widget that handles nothing, and may take text.
class Quiet final : public coil::core::Widget {
public:
    Quiet(UiContext& ui, bool text)
        : Widget(ui)
        , m_text{text} {
        setFocusable(true);
    }

    [[nodiscard]] bool takesText() const override { return m_text; }

private:
    bool m_text;
};

/// A focusable widget that takes text, typed at `area`.
class Typist final : public coil::core::Widget {
public:
    explicit Typist(UiContext& ui)
        : Widget(ui) {
        setFocusable(true);
    }

    [[nodiscard]] bool takesText() const override { return true; }

    [[nodiscard]] std::optional<Rect> textInputArea() const override { return area; }

    std::optional<Rect> area;
};

TEST(UiWindowInput, TheWindowSystemLearnsWhereTextIsTypedOnlyOnChanges) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    Typist& typist = h.root->addChild(std::make_unique<Typist>(h.context));
    const Rect caret{.origin = {.x = 30.0F, .y = 40.0F}, .size = {.width = 1.5F, .height = 20.0F}};
    typist.area = caret;
    ASSERT_TRUE(h.ui->router().setFocus(typist.handle()).has_value());
    h.ui->handleInput(PointerMoved{.window = h.window, .pointer = kP1, .position = kOverA});
    EXPECT_EQ(h.windows.textInputArea(h.window).value_or(std::nullopt), caret);

    Rect moved = caret;
    moved.origin.x = 50.0F;
    typist.area = moved;
    ASSERT_TRUE(h.ui->renderFrame().has_value());
    EXPECT_EQ(h.windows.textInputArea(h.window).value_or(std::nullopt), moved)
        << "a frame may move the caret";
}

TEST(UiWindowInput, FocusLeavingAWidgetThatTakesTextDropsItsComposition) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    const Typist& typist = h.root->addChild(std::make_unique<Typist>(h.context));
    const auto focus = [&h](WidgetHandle widget) {
        ASSERT_TRUE(h.ui->router().setFocus(widget).has_value());
        h.ui->handleInput(PointerMoved{.window = h.window, .pointer = kP1, .position = kOverA});
    };
    focus(typist.handle());
    EXPECT_EQ(h.windows.cancelledCompositions(h.window).value_or(-1), 0);
    focus(h.a->handle());
    EXPECT_EQ(h.windows.cancelledCompositions(h.window).value_or(-1), 1);
    focus(h.b->handle());
    EXPECT_EQ(h.windows.cancelledCompositions(h.window).value_or(-1), 1)
        << "A takes no text, so nothing was being composed for it";
}

TEST(UiWindowInput, OfferInputTellsWhichKeysAreLeftForShortcuts) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    const auto used = [&h](Key key, coil::platform::KeyModifiers modifiers = {}) {
        return h.ui->offerInput(
            KeyPressed{.window = h.window, .key = key, .modifiers = modifiers, .repeat = false});
    };
    const Quiet& plain = h.root->addChild(std::make_unique<Quiet>(h.context, false));
    const Quiet& text = h.root->addChild(std::make_unique<Quiet>(h.context, true));
    ASSERT_TRUE(h.ui->router().setFocus(plain.handle()).has_value());
    EXPECT_FALSE(used(Key::D));
    EXPECT_FALSE(used(Key::Delete)) << "nobody handled it";
    ASSERT_TRUE(h.ui->router().setFocus(text.handle()).has_value());
    EXPECT_TRUE(used(Key::D)) << "it types a d";
    EXPECT_TRUE(used(Key::D, {.shift = true}));
    EXPECT_FALSE(used(Key::D, {.control = true}));
    EXPECT_FALSE(used(Key::F5));
    EXPECT_TRUE(used(Key::Tab)) << "it moved the focus";
    ASSERT_TRUE(h.ui->router().setFocus(h.a->handle()).has_value());
    EXPECT_TRUE(used(Key::Enter)) << "A handles everything";
    EXPECT_FALSE(h.ui->offerInput(PointerPressed{.window = h.window, .position = kOverA}))
        << "only keys can be shortcuts";
}

} // namespace
