// Tooltips: when they show, where, and what hides them.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/tooltip_layer.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace {

using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::platform::PointerId;
using coil::widgets::Panel;
using coil::widgets::TooltipLayer;

constexpr PointerId kMouse{.value = 1};
constexpr std::chrono::milliseconds kDelay{500};
constexpr Point kOnLeft{.x = 10.0F, .y = 10.0F};
constexpr Point kOnRight{.x = 390.0F, .y = 10.0F};
constexpr Point kOnNeither{.x = 200.0F, .y = 10.0F};

/// A 400 x 100 window with a 100 x 100 box at each end, and the layer on top. Glyphs are 5 x 10.
struct Harness {
    coil::platform::testing::FakeClock clock;
    coil::platform::FrameScheduler frames{clock, std::chrono::milliseconds{1}};
    coil::render::testing::FakeTextEngine engine;
    coil::core::UiContext context;
    Panel root{context};
    Panel* left = nullptr;
    Panel* right = nullptr;
    TooltipLayer* layer = nullptr;
    coil::core::IntentRouter router{context, root.handle()};

    Harness() {
        context.setFrameScheduler(&frames);
        left = &addBox(coil::layout::Alignment::topStart(), "Left");
        right = &addBox(coil::layout::Alignment::topEnd(), "Right one");
        layer = &root.addChild(std::make_unique<TooltipLayer>(
            context, engine, clock,
            coil::widgets::TooltipStyle{.text = {.font = engine.addFont({}), .size = 10.0F},
                                        .delay = kDelay}));
        frame();
    }

    ~Harness() { context.setFrameScheduler(nullptr); }

    Harness(const Harness&) = delete;
    Harness& operator=(const Harness&) = delete;
    Harness(Harness&&) = delete;
    Harness& operator=(Harness&&) = delete;

    Panel& addBox(coil::layout::Alignment alignment, std::string tip) {
        Panel& box = root.addChild(std::make_unique<Panel>(
            context, coil::widgets::PanelStyle{
                         .background = coil::render::Color::fromHex(0x112233FFU), .border = {}}));
        EXPECT_TRUE(
            box.setModifiers(coil::layout::ModifierChain{}
                                 .then(coil::layout::align(alignment))
                                 .then(coil::layout::size({.width = 100.0F, .height = 100.0F})))
                .has_value());
        box.setTooltip(std::move(tip));
        return box;
    }

    void frame() {
        EXPECT_TRUE(layoutRoot(root, Size{.width = 400.0F, .height = 100.0F}).has_value());
        frames.frameRendered();
    }

    void move(Point to) {
        static_cast<void>(
            router.route(PointerMove{.window = {}, .pointer = kMouse, .position = to}));
        layer->follow(router);
        frame();
    }

    void click(Point at) {
        static_cast<void>(router.route(
            PointerDown{.window = {}, .pointer = kMouse, .position = at, .modifiers = {}}));
        static_cast<void>(router.route(PointerUp{.window = {}, .pointer = kMouse, .position = at}));
        layer->follow(router);
        frame();
    }

    /// The box on show; empty if there is none.
    [[nodiscard]] Rect box() const { return layer->boxBounds().value_or(Rect{}); }

    /// Lets the time pass that the loop would wait for, and renders what is due then.
    void rest() {
        const std::optional<coil::platform::Clock::Duration> budget = frames.waitBudget();
        ASSERT_TRUE(budget.has_value()) << "nothing would wake the application";
        ASSERT_TRUE(clock.advance(budget.value_or(coil::platform::Clock::Duration{})).has_value());
        frame();
    }
};

TEST(TooltipLayer, ShowsAfterTheDelayWhereThePointerCameToRest) {
    Harness h;
    h.move(kOnLeft);
    h.move({.x = 20.0F, .y = 30.0F});
    EXPECT_EQ(h.layer->shownText(), "");
    EXPECT_EQ(h.layer->boxBounds(), std::nullopt);
    h.rest();
    EXPECT_EQ(h.layer->shownText(), "Left");
    EXPECT_EQ(h.layer->boxBounds(), (Rect{.origin = {.x = 32.0F, .y = 48.0F},
                                          .size = {.width = 36.0F, .height = 18.0F}}));
    h.move({.x = 25.0F, .y = 30.0F});
    EXPECT_EQ(h.box().left(), 32.0F) << "it stays put while the pointer moves";
}

TEST(TooltipLayer, MovingOnShowsTheNextOneAtOnceAndLeavingHidesIt) {
    Harness h;
    h.move(kOnLeft);
    h.rest();
    h.move(kOnRight);
    EXPECT_EQ(h.layer->shownText(), "Right one");
    EXPECT_EQ(h.box().right(), 400.0F) << "kept inside the window";
    h.move(kOnNeither);
    EXPECT_EQ(h.layer->shownText(), "");
    EXPECT_EQ(h.frames.waitBudget(), std::nullopt);
}

TEST(TooltipLayer, APressHidesItUntilThePointerLeaves) {
    Harness h;
    h.move(kOnLeft);
    h.rest();
    h.click(kOnLeft);
    EXPECT_EQ(h.layer->shownText(), "");
    h.move({.x = 20.0F, .y = 30.0F});
    ASSERT_TRUE(h.clock.advance(kDelay).has_value());
    h.frame();
    EXPECT_EQ(h.layer->shownText(), "");
    h.move(kOnNeither);
    h.move(kOnLeft);
    h.rest();
    EXPECT_EQ(h.layer->shownText(), "Left");
}

TEST(TooltipLayer, WithoutRoomBelowItGoesAboveThePointer) {
    Harness h;
    h.move({.x = 10.0F, .y = 90.0F});
    h.rest();
    EXPECT_EQ(h.box().bottom(), 86.0F);
}

TEST(TooltipLayer, AParentsTooltipCoversItsChildrenAndTheLayerIsNeverHit) {
    Harness h;
    h.root.setTooltip("Window");
    h.right->setTooltip("");
    h.move(kOnRight);
    h.rest();
    EXPECT_EQ(h.layer->shownText(), "Window");
    EXPECT_EQ(h.root.findWidgetAt(kOnRight), h.right);
}

} // namespace
