// AutomationService: finding widgets by id, acting on them as input would, and screenshots that
// leave out what must not be seen.
#include <coil/automation/automation_service.hpp>
#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/testing/recording_widget.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/testing/recording_render_backend.hpp>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using coil::automation::Action;
using coil::automation::ActionKind;
using coil::automation::AutomationService;
using coil::core::Reply;
using coil::core::testing::addRecordingChild;
using coil::core::testing::DeliveryLog;
using coil::core::testing::RecordingWidget;
using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::layout::align;
using coil::layout::Alignment;
using coil::layout::ModifierChain;
using coil::platform::WindowId;

/// Draws two halves itself, "left" and "right", and keeps where presses land (root DIPs).
class Halves final : public coil::core::Widget {
public:
    explicit Halves(coil::core::UiContext& context)
        : Widget(context) {}

    [[nodiscard]] Reply onIntent(const coil::core::RoutedIntent& event) override {
        if (const auto* down = std::get_if<coil::core::PointerDown>(&event.intent())) {
            presses.push_back(down->position);
            shift.push_back(down->modifiers.shift);
            return Reply::handled();
        }
        return Reply::unhandled();
    }

    std::vector<coil::foundation::Point> presses;
    std::vector<bool> shift; ///< Whether Shift was held, for each press.

protected:
    [[nodiscard]] coil::core::AutomationInfo automationInfo() const override {
        return {.role = coil::core::AutomationRole::Group};
    }

    [[nodiscard]] std::vector<coil::core::AutomationPart> automationParts() const override {
        const coil::foundation::Rect all = contentBounds();
        const float half = all.size.width / 2.0F;
        const auto part = [&all, half](const char* name, float left) {
            return coil::core::AutomationPart{
                .segment = name,
                .info = {.role = coil::core::AutomationRole::Button, .name = name},
                .bounds = {.origin = {.x = left, .y = all.top()},
                           .size = {.width = half, .height = all.size.height}},
                .children = {}};
        };
        return {part("left", all.left()), part("right", all.left() + half)};
    }
};

/// A 200 x 100 window whose root holds "ok" (40 x 20, top left), which takes the focus,
/// "secret" (40 x 20, top right), hidden from screenshots, and "halves" (80 x 20, bottom left).
/// Laid out by a first frame.
struct Harness {
    Harness() {
        context.setFrameScheduler(&scheduler);
        window = windows.createWindow({.title = "w", .size = {.width = 200, .height = 100}})
                     .value_or(WindowId{});
        ui = coil::core::UiWindow::create(context, windows, renderer, window, makeTree())
                 .value_or(nullptr);
        if (ui) {
            EXPECT_TRUE(ui->renderFrame().has_value());
            EXPECT_TRUE(automation.addWindow(*ui, "main").has_value());
        }
    }

    /// The root, "ok" and "secret".
    std::unique_ptr<RecordingWidget> makeTree() {
        auto root = std::make_unique<RecordingWidget>(context, "root", log);
        const auto sized = [](Alignment where) {
            return ModifierChain{}
                .then(align(where))
                .then(coil::layout::size({.width = 40.0F, .height = 20.0F}));
        };
        ok = &addRecordingChild(*root, "ok", log, sized(Alignment::topStart()));
        secret = &addRecordingChild(*root, "secret", log, sized(Alignment::topEnd()));
        const bool named = root->setAutomationId("root").has_value() &&
                           ok->setAutomationId("ok").has_value() &&
                           secret->setAutomationId("secret").has_value();
        EXPECT_TRUE(named);
        ok->setFocusable(true);
        ok->setDefaultReply(Reply::handled());
        ok->ignore<coil::core::PointerEnter, coil::core::PointerLeave, coil::core::PointerMove>();
        secret->setScreenshotHidden(true);
        halves = &root->addChild(std::make_unique<Halves>(context));
        EXPECT_TRUE(
            halves
                ->setModifiers(ModifierChain{}
                                   .then(align(Alignment::bottomStart()))
                                   .then(coil::layout::size({.width = 80.0F, .height = 20.0F})))
                .has_value());
        EXPECT_TRUE(halves->setAutomationId("halves").has_value());
        return root;
    }

    [[nodiscard]] std::vector<std::string_view> deliveredTo(std::string_view name) const {
        std::vector<std::string_view> types;
        for (const auto& delivery : log) {
            if (delivery.receiver == name) {
                types.push_back(delivery.type);
            }
        }
        return types;
    }

    coil::platform::testing::FakeClock clock;
    coil::platform::testing::FakeWindowSystem windows{clock};
    coil::render::testing::RecordingRenderBackend renderer;
    coil::platform::FrameScheduler scheduler{clock, std::chrono::milliseconds{16}};
    coil::core::UiContext context;
    DeliveryLog log;
    WindowId window;
    RecordingWidget* ok = nullptr;
    RecordingWidget* secret = nullptr;
    Halves* halves = nullptr;
    std::unique_ptr<coil::core::UiWindow> ui;
    AutomationService automation;
};

TEST(AutomationService, FindsWidgetsByIdInTheirWindow) {
    const Harness h;
    ASSERT_NE(h.ui, nullptr);
    const auto found = h.automation.find("root/ok");
    ASSERT_TRUE(found.has_value()) << found.error().message();
    EXPECT_EQ(found->widget, h.ok->handle());
    EXPECT_EQ(h.automation.find("root/ok", "main").has_value(), true);
    EXPECT_EQ(h.automation.find("root/nothing").error().code(), ErrorCode::NotFound);
    EXPECT_EQ(h.automation.find("root/ok", "other").error().code(), ErrorCode::NotFound);
    ASSERT_EQ(h.automation.windows().size(), 1U);
    EXPECT_EQ(h.automation.windows().front().name, "main");
}

TEST(AutomationService, AWindowNameIsGivenOnce) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    EXPECT_EQ(h.automation.addWindow(*h.ui, "main").error().code(), ErrorCode::InvalidArgument);
    EXPECT_EQ(h.automation.addWindow(*h.ui, "").error().code(), ErrorCode::InvalidArgument);
    h.automation.removeWindow(h.ui.get());
    EXPECT_TRUE(h.automation.windows().empty());
}

TEST(AutomationService, AClickArrivesAsAPressAndAReleaseOfItsOwnPointer) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    ASSERT_TRUE(h.automation.perform("root/ok", Action{.kind = ActionKind::Click}).has_value());
    EXPECT_EQ(h.deliveredTo("ok"),
              (std::vector<std::string_view>{"FocusGained", "PointerDown", "PointerUp"}))
        << "as a real click, it gives the focus too";
    ASSERT_FALSE(h.log.empty());
    EXPECT_EQ(h.log.back().pointer, AutomationService::kVirtualPointer.value);
}

TEST(AutomationService, TypingFocusesTheWidgetFirst) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    ASSERT_TRUE(h.automation.perform("root/ok", Action{.kind = ActionKind::Type, .text = "hi"})
                    .has_value());
    EXPECT_EQ(h.ui->router().focused(), h.ok->handle());
    EXPECT_EQ(h.deliveredTo("ok"), (std::vector<std::string_view>{"FocusGained", "TextInput"}));
    ASSERT_TRUE(
        h.automation
            .perform("root/ok", Action{.kind = ActionKind::Key, .key = coil::platform::Key::Enter})
            .has_value());
    EXPECT_EQ(h.deliveredTo("ok").back(), "Activate") << "keys go through the bindings";
}

TEST(AutomationService, WhatCannotBeDoneFails) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    EXPECT_EQ(h.automation.perform("root/nothing", {}).error().code(), ErrorCode::NotFound);
    EXPECT_EQ(h.automation.perform("root/secret", Action{.kind = ActionKind::Focus}).error().code(),
              ErrorCode::InvalidArgument)
        << "it takes no focus";
    h.ok->setEnabled(false);
    EXPECT_EQ(h.automation.perform("root/ok", {}).error().code(), ErrorCode::InvalidArgument);
    EXPECT_TRUE(h.deliveredTo("ok").empty());
}

TEST(AutomationService, ScreenshotsCoverWhatIsHiddenFromThem) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    const Expected<coil::Image> shot = h.automation.screenshot();
    ASSERT_TRUE(shot.has_value()) << shot.error().message();
    EXPECT_EQ(shot->width(), 200U);
    const auto at = [&shot](std::uint32_t x, std::uint32_t y) {
        return shot->pixel(x, y).value_or(coil::Pixel{}).r;
    };
    EXPECT_EQ(at(170, 10), 0x80) << "the secret is covered";
    EXPECT_EQ(at(10, 10), 0) << "the rest is as it was drawn";
    EXPECT_EQ(at(150, 30), 0);
}

TEST(AutomationService, PartsAWidgetDrawsAreFoundAndHitWhereTheyAre) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    const auto right = h.automation.find("root/halves/right");
    ASSERT_TRUE(right.has_value()) << right.error().message();
    EXPECT_TRUE(right->part);
    EXPECT_EQ(right->widget, h.halves->handle());
    EXPECT_EQ(right->bounds.left(), 40.0F);
    EXPECT_EQ(right->bounds.top(), 80.0F);
    ASSERT_TRUE(h.automation.perform("root/halves/right", Action{.kind = ActionKind::Click}));
    ASSERT_TRUE(h.automation.perform("root/halves/left", Action{.kind = ActionKind::Click}));
    EXPECT_EQ(h.halves->presses, (std::vector<coil::foundation::Point>{{.x = 60.0F, .y = 90.0F},
                                                                       {.x = 20.0F, .y = 90.0F}}))
        << "each part is pressed in its middle, not the widget's";
}

TEST(AutomationService, PointerActionsMayGoToAPointInsideTheWidgetWithModifiersHeld) {
    Harness h;
    ASSERT_NE(h.ui, nullptr);
    Action click{.kind = ActionKind::Click};
    click.at = coil::foundation::Point{.x = 5.0F, .y = 95.0F};
    click.modifiers.shift = true;
    ASSERT_TRUE(h.automation.perform("root/halves", click));
    EXPECT_EQ(h.halves->presses, (std::vector<coil::foundation::Point>{{.x = 5.0F, .y = 95.0F}}));
    EXPECT_EQ(h.halves->shift, std::vector<bool>{true});
    click.at = coil::foundation::Point{.x = 120.0F, .y = 95.0F};
    EXPECT_EQ(h.automation.perform("root/halves", click).error().code(), ErrorCode::InvalidArgument)
        << "outside the widget";
    Action drag{.kind = ActionKind::DragTo, .to = {.x = 150.0F, .y = 50.0F}};
    drag.at = coil::foundation::Point{.x = 70.0F, .y = 85.0F};
    ASSERT_TRUE(h.automation.perform("root/halves", drag));
    ASSERT_EQ(h.halves->presses.size(), 2U);
    EXPECT_EQ(h.halves->presses.back(), (coil::foundation::Point{.x = 70.0F, .y = 85.0F}));
    EXPECT_EQ(h.halves->shift.back(), false);
}

} // namespace
