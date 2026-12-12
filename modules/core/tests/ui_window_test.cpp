// SPEC-0048: UiWindow binds a window, a render target and a widget tree.
#include "capture_backend.hpp"

#include <coil/core/testing/recording_widget.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/render_backend.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace {

using coil::core::DirectPresentation;
using coil::core::UiContext;
using coil::core::UiWindow;
using coil::core::testing::addRecordingChild;
using coil::core::testing::CaptureBackend;
using coil::core::testing::DeliveryLog;
using coil::core::testing::kCaptureRed;
using coil::core::testing::RecordingWidget;
using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::Image;
using coil::foundation::Pixel;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::platform::Clock;
using coil::platform::CloseRequested;
using coil::platform::FrameScheduler;
using coil::platform::Resized;
using coil::platform::WindowEvent;
using coil::platform::WindowId;
using coil::platform::WindowSize;
using coil::platform::testing::FakeClock;
using coil::platform::testing::FakeWindowSystem;
using coil::render::DrawList;
using coil::render::RenderTargetDesc;
using coil::render::RenderTargetId;

constexpr Clock::Duration kInterval = std::chrono::milliseconds{16};
constexpr Pixel kBlack{.r = 0, .g = 0, .b = 0, .a = 255};

/// Whether `image` has pixels and all of them are `pixel`.
bool filledWith(const Image& image, Pixel pixel) {
    return !image.pixels().empty() &&
           std::ranges::all_of(image.pixels(), [pixel](Pixel p) { return p == pixel; });
}

/// A 200 x 100 window at scale 1, a context with a 16 ms scheduler, and a CaptureBackend.
struct Harness {
    Harness() {
        context.setFrameScheduler(&scheduler);
        const Expected<WindowId> created = windows.createWindow(
            {.title = "w", .size = WindowSize{.width = 200, .height = 100}, .resizable = true});
        EXPECT_TRUE(created.has_value());
        if (created) {
            window = *created;
        }
        static_cast<void>(windows.pollEvents());
    }

    /// Creates the UiWindow with a RecordingWidget root, failing the test on error.
    std::unique_ptr<UiWindow> makeWindow() {
        auto rootWidget = std::make_unique<RecordingWidget>(context, "R", log);
        root = rootWidget.get();
        Expected<std::unique_ptr<UiWindow>> ui =
            UiWindow::create(context, windows, renderer, window, std::move(rootWidget));
        EXPECT_TRUE(ui.has_value());
        return ui ? std::move(*ui) : nullptr;
    }

    /// The single target created so far, failing the test otherwise.
    [[nodiscard]] RenderTargetId target() const {
        EXPECT_EQ(renderer.created().size(), 1U);
        return renderer.created().empty() ? RenderTargetId{} : renderer.created().front();
    }

    /// The description of target `id`, failing the test if it doesn't exist.
    [[nodiscard]] RenderTargetDesc descOf(RenderTargetId id) const {
        const Expected<RenderTargetDesc> desc = renderer.recording().desc(id);
        EXPECT_TRUE(desc.has_value()) << "no such target";
        return desc.value_or(RenderTargetDesc{});
    }

    /// Hands every pending window event to `ui`.
    void deliverEvents(UiWindow& ui) {
        for (const WindowEvent& event : windows.pollEvents()) {
            ui.handleWindowEvent(event);
        }
    }

    /// Renders a frame (failing the test on error), then lets the frame interval pass so that the
    /// next requested frame is due at once.
    void renderAndWait(UiWindow& ui) {
        const Expected<void> rendered = ui.renderFrame();
        EXPECT_TRUE(rendered.has_value()) << "renderFrame failed";
        const Expected<void> advanced = clock.advance(kInterval);
        EXPECT_TRUE(advanced.has_value());
    }

    /// A direct presentation that creates targets with `renderer`, recording each description, and
    /// counts frameDone calls, recording the presents made by then; frameDone returns `doneResult`.
    DirectPresentation direct() {
        return DirectPresentation{.createTarget =
                                      [this](const RenderTargetDesc& desc) {
                                          directDescs.push_back(desc);
                                          return renderer.createTarget(desc);
                                      },
                                  .frameDone = [this] -> Expected<void> {
                                      ++framesDone;
                                      const Expected<std::size_t> presents =
                                          renderer.recording().presentCount(target());
                                      presentsAtDone.push_back(presents.value_or(0));
                                      return doneResult;
                                  }};
    }

    /// Creates the UiWindow with a RecordingWidget root and direct(), failing the test on error.
    std::unique_ptr<UiWindow> makeDirectWindow() {
        auto rootWidget = std::make_unique<RecordingWidget>(context, "R", log);
        root = rootWidget.get();
        Expected<std::unique_ptr<UiWindow>> ui =
            UiWindow::create(context, windows, renderer, window, std::move(rootWidget), direct());
        EXPECT_TRUE(ui.has_value());
        return ui ? std::move(*ui) : nullptr;
    }

    FakeClock clock;
    FakeWindowSystem windows{clock};
    CaptureBackend renderer;
    std::vector<RenderTargetDesc> directDescs;
    int framesDone = 0;
    std::vector<std::size_t> presentsAtDone;
    Expected<void> doneResult;
    FrameScheduler scheduler{clock, kInterval};
    UiContext context;
    DeliveryLog log;
    WindowId window;
    RecordingWidget* root = nullptr;
};

TEST(UiWindow, AC1_CreateBindsATargetAndRequestsAFrame) {
    Harness h;
    const std::unique_ptr<UiWindow> ui = h.makeWindow();
    ASSERT_NE(ui, nullptr);
    const Expected<RenderTargetDesc> desc = h.renderer.recording().desc(h.target());
    ASSERT_TRUE(desc.has_value());
    EXPECT_EQ(*desc, (RenderTargetDesc{.size = Size{.width = 200, .height = 100}, .scale = 1.0F}));
    EXPECT_EQ(&ui->root(), h.root);
    EXPECT_EQ(ui->window(), h.window);
    EXPECT_TRUE(h.scheduler.frameDue());
}

TEST(UiWindow, AC2_UnknownWindowFails) {
    Harness h;
    const Expected<std::unique_ptr<UiWindow>> ui =
        UiWindow::create(h.context, h.windows, h.renderer, WindowId{.value = 999},
                         std::make_unique<RecordingWidget>(h.context, "R", h.log));
    ASSERT_FALSE(ui.has_value());
    EXPECT_EQ(ui.error().code(), ErrorCode::NotFound);
    EXPECT_TRUE(h.renderer.created().empty());
}

TEST(UiWindow, AC3_RenderFrameLaysOutPaintsAndPresents) {
    Harness h;
    const std::unique_ptr<UiWindow> ui = h.makeWindow();
    ASSERT_NE(ui, nullptr);
    ASSERT_TRUE(ui->renderFrame().has_value());

    EXPECT_EQ(h.root->bounds(),
              (Rect{.origin = Point{}, .size = Size{.width = 200, .height = 100}}));
    DrawList expected;
    h.root->paintTree(expected);
    const auto frames = h.renderer.recording().frames(h.target());
    ASSERT_TRUE(frames.has_value());
    EXPECT_EQ(*frames, std::vector<DrawList>{expected});
    const Expected<std::size_t> presents = h.renderer.recording().presentCount(h.target());
    ASSERT_TRUE(presents.has_value());
    EXPECT_EQ(*presents, 1U);
    const Expected<Image> shown = h.windows.framebuffer(h.window);
    ASSERT_TRUE(shown.has_value());
    EXPECT_TRUE(filledWith(*shown, kCaptureRed));
    EXPECT_FALSE(h.scheduler.frameDue());
}

TEST(UiWindow, AC4_ResizeAndScaleRequestAFrame) {
    Harness h;
    const std::unique_ptr<UiWindow> ui = h.makeWindow();
    ASSERT_NE(ui, nullptr);
    h.renderAndWait(*ui);
    ASSERT_FALSE(h.scheduler.frameDue());

    ASSERT_TRUE(
        h.windows.userResize(h.window, WindowSize{.width = 300, .height = 150}).has_value());
    h.deliverEvents(*ui);
    EXPECT_TRUE(h.scheduler.frameDue());
    h.renderAndWait(*ui);
    EXPECT_EQ(h.descOf(h.target()),
              (RenderTargetDesc{.size = Size{.width = 300, .height = 150}, .scale = 1.0F}));
    EXPECT_EQ(h.root->bounds(),
              (Rect{.origin = Point{}, .size = Size{.width = 300, .height = 150}}));

    ASSERT_FALSE(h.scheduler.frameDue());
    ASSERT_TRUE(h.windows.changeDisplayScale(h.window, 2.0F).has_value());
    h.deliverEvents(*ui);
    EXPECT_TRUE(h.scheduler.frameDue());
    h.renderAndWait(*ui);
    EXPECT_EQ(h.descOf(h.target()),
              (RenderTargetDesc{.size = Size{.width = 300, .height = 150}, .scale = 2.0F}));
}

TEST(UiWindow, AC5_OtherEventsChangeNothing) {
    Harness h;
    const std::unique_ptr<UiWindow> ui = h.makeWindow();
    ASSERT_NE(ui, nullptr);
    h.renderAndWait(*ui);
    ASSERT_FALSE(h.scheduler.frameDue());

    ui->handleWindowEvent(CloseRequested{.window = h.window});
    ui->handleWindowEvent(Resized{.window = WindowId{.value = h.window.value + 1},
                                  .size = WindowSize{.width = 10, .height = 10}});
    EXPECT_FALSE(h.scheduler.frameDue());
    EXPECT_EQ(h.scheduler.waitBudget(), std::nullopt);
}

TEST(UiWindow, AC6_PendingCaptureIsUnavailable) {
    Harness h;
    const std::unique_ptr<UiWindow> ui = h.makeWindow();
    ASSERT_NE(ui, nullptr);
    // Control: with ready captures, a frame renders.
    h.renderAndWait(*ui);

    h.renderer.setCapturesPending(true);
    // A pixel-size change turns the fake's framebuffer black and requests a frame.
    ASSERT_TRUE(
        h.windows.userResize(h.window, WindowSize{.width = 300, .height = 150}).has_value());
    h.deliverEvents(*ui);
    ASSERT_TRUE(h.scheduler.frameDue());

    const Expected<void> rendered = ui->renderFrame();
    ASSERT_FALSE(rendered.has_value());
    EXPECT_EQ(rendered.error().code(), ErrorCode::Unavailable);
    const Expected<Image> shown = h.windows.framebuffer(h.window);
    ASSERT_TRUE(shown.has_value());
    EXPECT_TRUE(filledWith(*shown, kBlack));
    EXPECT_TRUE(h.scheduler.frameDue());
}

TEST(UiWindow, AC7_DestroyReleasesTargetAndTree) {
    Harness h;
    std::unique_ptr<UiWindow> ui = h.makeWindow();
    ASSERT_NE(ui, nullptr);
    addRecordingChild(ui->root(), "A", h.log);
    const RenderTargetId id = h.target();
    ASSERT_TRUE(h.renderer.recording().desc(id).has_value());
    ASSERT_EQ(h.context.widgetCount(), 2U);

    ui.reset();
    const Expected<RenderTargetDesc> desc = h.renderer.recording().desc(id);
    ASSERT_FALSE(desc.has_value());
    EXPECT_EQ(desc.error().code(), ErrorCode::NotFound);
    EXPECT_EQ(h.context.widgetCount(), 0U);
}

TEST(UiWindow, AC9_DirectCreatesTheTargetThroughTheCallback) {
    Harness h;
    const std::unique_ptr<UiWindow> ui = h.makeDirectWindow();
    ASSERT_NE(ui, nullptr);
    const RenderTargetDesc expected{.size = Size{.width = 200, .height = 100}, .scale = 1.0F};
    EXPECT_EQ(h.directDescs, std::vector<RenderTargetDesc>{expected});
    EXPECT_EQ(h.descOf(h.target()), expected);
    EXPECT_TRUE(h.scheduler.frameDue());
}

TEST(UiWindow, AC10_DirectFrameCallsFrameDoneAfterPresentInsteadOfCapturing) {
    Harness h;
    const std::unique_ptr<UiWindow> ui = h.makeDirectWindow();
    ASSERT_NE(ui, nullptr);
    // A capture would fail (rule 5), so a successful frame proves none was taken.
    h.renderer.setCapturesPending(true);

    ASSERT_TRUE(ui->renderFrame().has_value());
    DrawList expected;
    h.root->paintTree(expected);
    const auto frames = h.renderer.recording().frames(h.target());
    ASSERT_TRUE(frames.has_value());
    EXPECT_EQ(*frames, std::vector<DrawList>{expected});
    EXPECT_EQ(h.framesDone, 1);
    EXPECT_EQ(h.presentsAtDone, std::vector<std::size_t>{1U});
    const Expected<Image> shown = h.windows.framebuffer(h.window);
    ASSERT_TRUE(shown.has_value());
    EXPECT_TRUE(filledWith(*shown, kBlack)); // nothing went through presentImage
    EXPECT_FALSE(h.scheduler.frameDue());
}

TEST(UiWindow, AC11_DirectResizeResizesTheCallbacksTarget) {
    Harness h;
    const std::unique_ptr<UiWindow> ui = h.makeDirectWindow();
    ASSERT_NE(ui, nullptr);
    h.renderAndWait(*ui);
    ASSERT_TRUE(
        h.windows.userResize(h.window, WindowSize{.width = 300, .height = 150}).has_value());
    h.deliverEvents(*ui);
    ASSERT_TRUE(h.scheduler.frameDue());

    h.renderAndWait(*ui);
    EXPECT_EQ(h.descOf(h.target()),
              (RenderTargetDesc{.size = Size{.width = 300, .height = 150}, .scale = 1.0F}));
    EXPECT_EQ(h.directDescs.size(), 1U); // resized, not created again
    EXPECT_EQ(h.framesDone, 2);
}

TEST(UiWindow, AC12_DirectErrorsAreReportedAndLeaveTheFrameDue) {
    Harness h;
    h.doneResult = std::unexpected{coil::Error{ErrorCode::Unavailable, "swap failed"}};
    const std::unique_ptr<UiWindow> ui = h.makeDirectWindow();
    ASSERT_NE(ui, nullptr);
    const Expected<void> rendered = ui->renderFrame();
    ASSERT_FALSE(rendered.has_value());
    EXPECT_EQ(rendered.error().code(), ErrorCode::Unavailable);
    EXPECT_TRUE(h.scheduler.frameDue());

    // A target the callback cannot create fails create() with its error.
    Harness failing;
    DirectPresentation direct = failing.direct();
    direct.createTarget = [](const RenderTargetDesc& /*desc*/) -> Expected<RenderTargetId> {
        return std::unexpected{coil::Error{ErrorCode::Unavailable, "no framebuffer"}};
    };
    const Expected<std::unique_ptr<UiWindow>> refused = UiWindow::create(
        failing.context, failing.windows, failing.renderer, failing.window,
        std::make_unique<RecordingWidget>(failing.context, "R", failing.log), std::move(direct));
    ASSERT_FALSE(refused.has_value());
    EXPECT_EQ(refused.error().code(), ErrorCode::Unavailable);
    EXPECT_FALSE(failing.scheduler.frameDue());
}

TEST(UiWindow, AC13_AfterLayoutRunsBetweenLayoutAndPaintAndItsErrorEndsTheFrame) {
    Harness h;
    const std::unique_ptr<UiWindow> ui = h.makeWindow();
    ASSERT_NE(ui, nullptr);
    std::vector<Rect> boundsSeen;
    std::size_t framesBefore = 99;
    Expected<void> result;
    ui->setAfterLayout([&] -> Expected<void> {
        boundsSeen.push_back(h.root->bounds());
        framesBefore =
            h.renderer.recording().frames(h.target()).value_or(std::vector<DrawList>{}).size();
        return result;
    });
    ASSERT_TRUE(ui->renderFrame().has_value());
    const std::vector<Rect> firstLayout{
        Rect{.origin = Point{}, .size = Size{.width = 200, .height = 100}}};
    EXPECT_EQ(boundsSeen, firstLayout);
    EXPECT_EQ(framesBefore, 0U); // called before the frame was submitted

    ASSERT_TRUE(h.clock.advance(kInterval).has_value());
    ASSERT_TRUE(
        h.windows.userResize(h.window, WindowSize{.width = 300, .height = 150}).has_value());
    h.deliverEvents(*ui);
    result = std::unexpected{coil::Error{ErrorCode::Unavailable, "no surface"}};
    const Expected<void> rendered = ui->renderFrame();
    ASSERT_FALSE(rendered.has_value());
    EXPECT_EQ(rendered.error().code(), ErrorCode::Unavailable);
    EXPECT_EQ(boundsSeen.back().size, (Size{.width = 300, .height = 150})); // the new layout
    EXPECT_EQ(h.renderer.recording().frames(h.target()).value_or(std::vector<DrawList>{}).size(),
              1U);
    EXPECT_TRUE(h.scheduler.frameDue());
}

TEST(UiWindowDeathTest, AC8_OffThreadRenderDies) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            Harness h;
            const std::unique_ptr<UiWindow> ui = h.makeWindow();
            std::thread other([&ui] {
                const bool rendered = ui->renderFrame().has_value();
                EXPECT_FALSE(rendered);
            });
            other.join();
        },
        "precondition failed");
}

} // namespace
