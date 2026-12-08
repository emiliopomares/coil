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
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace {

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

    FakeClock clock;
    FakeWindowSystem windows{clock};
    CaptureBackend renderer;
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
