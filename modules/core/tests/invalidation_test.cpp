// SPEC-0050: widget invalidation requests frames; an idle loop renders only on change.
#include "capture_backend.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/ui_window.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/app_runner.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/frame_scheduler.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/render_backend.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::PointerDown;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::UiContext;
using coil::core::UiWindow;
using coil::core::Widget;
using coil::core::testing::CaptureBackend;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::platform::AppDelegate;
using coil::platform::Clock;
using coil::platform::CloseRequested;
using coil::platform::FrameScheduler;
using coil::platform::IterationResult;
using coil::platform::OwnLoopRunner;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using coil::platform::PointerPressed;
using coil::platform::RawInputEvent;
using coil::platform::WindowEvent;
using coil::platform::WindowId;
using coil::platform::WindowSize;
using coil::platform::testing::FakeClock;
using coil::platform::testing::FakeWindowSystem;
using coil::render::Color;
using coil::render::DrawCommand;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::Painter;
using coil::render::RenderTargetId;

constexpr Clock::Duration kInterval = std::chrono::milliseconds{16};
constexpr Color kOff = Color::fromRgba8(0, 0, 255);
constexpr Color kOn = Color::fromRgba8(0, 255, 0);

/// A widget that draws nothing.
class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

/// Fills its content with kOff, or kOn after an odd number of PointerDowns; each PointerDown flips
/// it and invalidates.
class Toggle final : public Widget {
public:
    explicit Toggle(UiContext& ui)
        : Widget(ui) {}

    [[nodiscard]] Reply onIntent(const RoutedIntent& event) override {
        if (!std::holds_alternative<PointerDown>(event.intent())) {
            return Reply::unhandled();
        }
        m_on = !m_on;
        invalidate();
        return Reply::handled();
    }

protected:
    void paint(Painter& painter) const override {
        painter.fillRect(contentBounds(), m_on ? kOn : kOff);
    }

private:
    bool m_on = false;
};

/// A context with a 16 ms frame scheduler on a fake clock, settled: a frame was rendered and the
/// interval has passed, so nothing is due and the next request is due at once.
struct Scheduled {
    Scheduled() {
        context.setFrameScheduler(&scheduler);
        settle();
    }

    void settle() {
        scheduler.frameRendered();
        const Expected<void> advanced = clock.advance(kInterval);
        EXPECT_TRUE(advanced.has_value());
    }

    FakeClock clock;
    FrameScheduler scheduler{clock, kInterval};
    UiContext context;
};

TEST(Invalidation, AC1_InvalidationsCoalesce) {
    Scheduled s;
    Box widget{s.context};
    ASSERT_FALSE(s.scheduler.frameDue());
    widget.invalidate();
    widget.invalidate();
    widget.invalidate();
    EXPECT_TRUE(s.scheduler.frameDue());
    s.scheduler.frameRendered();
    EXPECT_FALSE(s.scheduler.frameDue());
    EXPECT_EQ(s.scheduler.waitBudget(), std::nullopt);
}

TEST(Invalidation, AC2_NoSchedulerIsHarmless) {
    UiContext bare;
    Box alone{bare};
    alone.invalidate();
    EXPECT_EQ(bare.frameScheduler(), nullptr);

    // Control: with a scheduler, the same call makes a frame due.
    Scheduled s;
    Box widget{s.context};
    widget.invalidate();
    EXPECT_TRUE(s.scheduler.frameDue());
}

TEST(Invalidation, AC3_TreeChangesInvalidate) {
    Scheduled s;
    Box root{s.context};

    Box& first = root.addChild(std::make_unique<Box>(s.context));
    EXPECT_TRUE(s.scheduler.frameDue()) << "addChild";
    s.settle();

    root.insertChild(0, std::make_unique<Box>(s.context));
    EXPECT_TRUE(s.scheduler.frameDue()) << "insertChild";
    s.settle();

    root.removeChild(first);
    EXPECT_TRUE(s.scheduler.frameDue()) << "removeChild";
}

TEST(Invalidation, AC4_TakeChildInvalidates) {
    Scheduled s;
    Box root{s.context};
    Box& child = root.addChild(std::make_unique<Box>(s.context));
    s.settle();
    ASSERT_FALSE(s.scheduler.frameDue());

    const std::unique_ptr<Widget> taken = root.takeChild(child);
    EXPECT_NE(taken, nullptr);
    EXPECT_TRUE(s.scheduler.frameDue());
}

/// The application's loop body: quits on a close request, hands window events and raw input to the
/// window, renders when a frame is due and waits as long as the scheduler allows. Records each
/// returned wait.
class LoopBody final : public AppDelegate {
public:
    LoopBody(FakeWindowSystem& windows, FrameScheduler& scheduler, UiWindow& ui)
        : m_windows{&windows}
        , m_scheduler{&scheduler}
        , m_ui{&ui} {}

    [[nodiscard]] Expected<IterationResult> iterate(std::span<const WindowEvent> events) override {
        for (const WindowEvent& event : events) {
            if (std::holds_alternative<CloseRequested>(event)) {
                return IterationResult{.wait = std::nullopt, .quit = true};
            }
            m_ui->handleWindowEvent(event);
        }
        for (const RawInputEvent& input : m_windows->pollInput()) {
            m_ui->handleInput(input);
        }
        if (m_scheduler->frameDue()) {
            if (Expected<void> rendered = m_ui->renderFrame(); !rendered) {
                return std::unexpected{rendered.error()};
            }
        }
        const std::optional<Clock::Duration> wait = m_scheduler->waitBudget();
        m_waits.push_back(wait);
        return IterationResult{.wait = wait, .quit = false};
    }

    [[nodiscard]] const std::vector<std::optional<Clock::Duration>>& waits() const {
        return m_waits;
    }

private:
    FakeWindowSystem* m_windows;
    FrameScheduler* m_scheduler;
    UiWindow* m_ui;
    std::vector<std::optional<Clock::Duration>> m_waits;
};

/// Whether `frame` fills a rectangle with `color`.
bool fills(const DrawList& frame, Color color) {
    return std::ranges::any_of(frame.commands(), [color](const DrawCommand& command) {
        const auto* fill = std::get_if<FillRect>(&command);
        return fill != nullptr && fill->paint == coil::render::Paint{color};
    });
}

TEST(Invalidation, AC5_IdleLoopRendersOnlyOnChange) {
    FakeClock clock;
    FakeWindowSystem windows{clock};
    CaptureBackend renderer;
    FrameScheduler scheduler{clock, kInterval};
    UiContext context;
    context.setFrameScheduler(&scheduler);

    const Expected<WindowId> created = windows.createWindow(
        {.title = "w", .size = WindowSize{.width = 200, .height = 100}, .resizable = true});
    ASSERT_TRUE(created.has_value());
    const WindowId window = *created;
    static_cast<void>(windows.pollEvents());

    auto root = std::make_unique<Box>(context);
    root->addChild(std::make_unique<Toggle>(context));
    Expected<std::unique_ptr<UiWindow>> made =
        UiWindow::create(context, windows, renderer, window, std::move(root));
    ASSERT_TRUE(made.has_value());
    UiWindow& ui = **made;
    ASSERT_EQ(renderer.created().size(), 1U);
    const RenderTargetId target = renderer.created().front();

    // Wait 1 delivers the press; later waits close the window once two frames have rendered (or
    // after kCap waits, so a broken loop still ends).
    constexpr int kCap = 10;
    int waits = 0;
    windows.setWaitHook([&] {
        ++waits;
        if (waits == 1) {
            const Expected<void> injected =
                windows.injectInput(PointerPressed{.window = window,
                                                   .pointer = PointerId{.value = 1},
                                                   .button = PointerButton::Primary,
                                                   .position = Point{.x = 50.0F, .y = 50.0F}});
            EXPECT_TRUE(injected.has_value()) << "injectInput failed";
            return;
        }
        const Expected<std::vector<DrawList>> frames = renderer.recording().frames(target);
        if ((frames.has_value() && frames->size() >= 2) || waits >= kCap) {
            const Expected<void> closed = windows.requestClose(window);
            EXPECT_TRUE(closed.has_value()) << "requestClose failed";
        }
    });

    LoopBody body{windows, scheduler, ui};
    OwnLoopRunner runner{windows};
    EXPECT_TRUE(runner.run(body).has_value());

    const Expected<std::vector<DrawList>> frames = renderer.recording().frames(target);
    ASSERT_TRUE(frames.has_value());
    ASSERT_EQ(frames->size(), 2U);
    EXPECT_TRUE(fills(frames->at(0), kOff));
    EXPECT_TRUE(fills(frames->at(1), kOn));
    // Idle after the first frame, the frame interval after the press, idle after the second frame.
    EXPECT_EQ(body.waits(),
              (std::vector<std::optional<Clock::Duration>>{std::nullopt, kInterval, std::nullopt}));
    EXPECT_LT(waits, kCap);
}

} // namespace
