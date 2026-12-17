// Messages in the corner: how long they stay, and what closes them.
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/notification_layer.hpp>
#include <coil/widgets/panels.hpp>
#include <coil/widgets/theme.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::widgets::Notification;
using coil::widgets::NotificationKind;
using coil::widgets::NotificationLayer;
using std::chrono::milliseconds;

Point centre(Rect rect) {
    return {.x = rect.left() + (rect.size.width / 2.0F),
            .y = rect.top() + (rect.size.height / 2.0F)};
}

/// A 600 x 400 window whose notifications last a second, three at a time.
struct Harness {
    coil::platform::testing::FakeClock clock;
    coil::platform::FrameScheduler frames{clock, milliseconds{1}};
    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    coil::widgets::Panel root{context};
    coil::core::IntentRouter router{context, root.handle()};
    NotificationLayer* layer = nullptr;

    explicit Harness(milliseconds fade = milliseconds{0}) {
        context.setFrameScheduler(&frames);
        const coil::widgets::Theme theme{.font = engine.addFont({})};
        coil::widgets::NotificationStyle style = theme.notificationStyle();
        style.duration = milliseconds{1000};
        style.most = 3;
        style.fade = fade;
        layer = &root.addChild(std::make_unique<NotificationLayer>(context, engine, clock, style));
    }

    void notify(Notification what) {
        EXPECT_TRUE(layer->notify(std::move(what)).has_value());
        layOut();
    }

    void layOut() {
        EXPECT_TRUE(
            coil::layout::layoutRoot(root, {.width = 600.0F, .height = 400.0F}).has_value());
    }

    void wait(milliseconds time) {
        EXPECT_TRUE(clock.advance(time).has_value());
        layOut();
    }

    void move(Point at) {
        static_cast<void>(router.route(coil::core::PointerMove{.position = at}));
    }

    void press(Point at) {
        static_cast<void>(router.route(coil::core::PointerDown{
            .button = coil::platform::PointerButton::Primary, .position = at}));
        layOut();
    }

    [[nodiscard]] std::vector<std::string> texts() const {
        std::vector<std::string> all;
        all.reserve(layer->count());
        for (std::size_t i = 0; i < layer->count(); ++i) {
            all.push_back(layer->text(i));
        }
        return all;
    }
};

using Texts = std::vector<std::string>;

TEST(NotificationLayer, EachGoesAfterItsTimeAndAsksForTheFrameThatRemovesIt) {
    Harness h;
    h.notify({.text = "first"});
    h.wait(milliseconds{600});
    h.notify({.kind = NotificationKind::Warning, .text = "stays", .stays = true});
    h.notify({.text = "last"});
    h.frames.frameRendered();
    EXPECT_FALSE(h.frames.frameDue());
    EXPECT_TRUE(h.clock.advance(milliseconds{400}).has_value());
    EXPECT_TRUE(h.frames.frameDue());
    h.layOut();
    EXPECT_EQ(h.texts(), (Texts{"stays", "last"}));
    h.wait(milliseconds{5000});
    EXPECT_EQ(h.texts(), (Texts{"stays"}));
}

TEST(NotificationLayer, TheyStackUpFromTheCornerWithTheNewestAtTheBottom) {
    Harness h;
    h.notify({.text = "old"});
    h.notify({.text = "new"});
    const Rect old = h.layer->boxBounds(0);
    const Rect fresh = h.layer->boxBounds(1);
    EXPECT_LT(old.bottom(), fresh.top());
    EXPECT_EQ(fresh.right(), 592.0F);
    EXPECT_EQ(fresh.bottom(), 392.0F);
}

TEST(NotificationLayer, WithTooManyTheOldestGoes) {
    Harness h;
    for (const char* const text : {"a", "b", "c", "d"}) {
        h.notify({.text = text});
    }
    EXPECT_EQ(h.texts(), (Texts{"b", "c", "d"}));
}

TEST(NotificationLayer, NoneGoesWhileThePointerIsOnOne) {
    Harness h;
    h.notify({.text = "a"});
    h.move(centre(h.layer->boxBounds(0)));
    h.wait(milliseconds{3000});
    EXPECT_EQ(h.texts(), (Texts{"a"}));
    h.move({.x = 10.0F, .y = 10.0F});
    h.wait(milliseconds{900});
    EXPECT_EQ(h.texts(), (Texts{"a"})) << "its whole time again";
    h.wait(milliseconds{100});
    EXPECT_TRUE(h.texts().empty());
}

TEST(NotificationLayer, TheCrossClosesOneAndTheActionRunsOnce) {
    Harness h;
    int undone = 0;
    h.notify({.text = "Deleted", .action = "Undo", .onAction = [&undone] { ++undone; }});
    h.notify({.text = "Other"});
    EXPECT_FALSE(h.layer->actionBounds(1).has_value());
    h.press(centre(h.layer->closeBounds(1)));
    EXPECT_EQ(h.texts(), (Texts{"Deleted"}));
    h.press(centre(h.layer->actionBounds(0).value_or(Rect{})));
    EXPECT_EQ(undone, 1);
    EXPECT_TRUE(h.texts().empty());
}

TEST(NotificationLayer, ThePointerReachesWhatIsBeside) {
    Harness h;
    h.notify({.text = "a"});
    EXPECT_EQ(h.root.findWidgetAt(centre(h.layer->boxBounds(0))), h.layer);
    EXPECT_NE(h.root.findWidgetAt({.x = 10.0F, .y = 10.0F}), h.layer);
}

/// How opaque the first box painted is.
float firstAlpha(const Harness& h) {
    coil::render::DrawList list;
    h.root.paintTree(list);
    for (const auto& command : list.commands()) {
        if (const auto* const box = std::get_if<coil::render::FillRoundedRect>(&command);
            box != nullptr && box->softness == 0.0F) {
            const auto* const color = std::get_if<coil::render::Color>(&box->paint);
            return color != nullptr ? color->a : -1.0F;
        }
    }
    return -1.0F;
}

TEST(NotificationLayer, EachFadesInAndOut) {
    Harness h{milliseconds{100}};
    h.notify({.text = "a"});
    EXPECT_FLOAT_EQ(firstAlpha(h), 0.0F);
    h.wait(milliseconds{50});
    EXPECT_FLOAT_EQ(firstAlpha(h), 0.5F);
    h.frames.frameRendered();
    EXPECT_EQ(h.frames.waitBudget(), milliseconds{1}) << "it goes on";
    h.wait(milliseconds{50});
    EXPECT_FLOAT_EQ(firstAlpha(h), 1.0F);
    h.frames.frameRendered();
    EXPECT_EQ(h.frames.waitBudget(), milliseconds{800}) << "until it starts to go";
    h.wait(milliseconds{875});
    EXPECT_FLOAT_EQ(firstAlpha(h), 0.25F);
    h.move(centre(h.layer->boxBounds(0)));
    h.layOut();
    EXPECT_FLOAT_EQ(firstAlpha(h), 1.0F) << "someone looks at it";
}

} // namespace
