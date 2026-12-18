#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/foundation/image.hpp>
#include <coil/platform/clock.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/input_source_contract.hpp>
#include <coil/platform/testing/fake_clock.hpp>
#include <coil/platform/testing/fake_window_system.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/platform/window_system_contract.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace coil::platform {

template <>
struct WindowSystemContractTraits<testing::FakeWindowSystem> {
    static std::unique_ptr<WindowSystem> make() {
        return std::make_unique<testing::FakeWindowSystem>();
    }

    static void requestClose(WindowSystem& system, WindowId id) {
        auto& fake = dynamic_cast<testing::FakeWindowSystem&>(system);
        ASSERT_TRUE(succeeds(fake.requestClose(id)));
    }

    static void userResize(WindowSystem& system, WindowId id, WindowSize size) {
        auto& fake = dynamic_cast<testing::FakeWindowSystem&>(system);
        ASSERT_TRUE(succeeds(fake.userResize(id, size)));
    }

    static Expected<Image> framebuffer(const WindowSystem& system, WindowId id) {
        return dynamic_cast<const testing::FakeWindowSystem&>(system).framebuffer(id);
    }
};

using FakeImplementations = ::testing::Types<testing::FakeWindowSystem>;
INSTANTIATE_TYPED_TEST_SUITE_P(Fake, WindowSystemContract, FakeImplementations);

/// Injects events through the fake's test control, with increasing timestamps.
template <>
struct InputSourceContractTraits<testing::FakeWindowSystem> {
    static std::unique_ptr<WindowSystem> make() {
        return std::make_unique<testing::FakeWindowSystem>();
    }

    static InputSource& input(WindowSystem& system) {
        return dynamic_cast<testing::FakeWindowSystem&>(system);
    }

    static void move(WindowSystem& system, WindowId id, Point position) {
        inject(system, PointerMoved{.window = id, .pointer = kMouse, .position = position});
    }

    static void press(WindowSystem& system, WindowId id, PointerButton button, Point position) {
        inject(system,
               PointerPressed{
                   .window = id, .pointer = kMouse, .button = button, .position = position});
    }

    static void release(WindowSystem& system, WindowId id, PointerButton button, Point position) {
        inject(system,
               PointerReleased{
                   .window = id, .pointer = kMouse, .button = button, .position = position});
    }

    static void scroll(WindowSystem& system, WindowId id, Point position, float dx, float dy) {
        inject(
            system,
            PointerScrolled{
                .window = id, .pointer = kMouse, .position = position, .deltaX = dx, .deltaY = dy});
    }

    static void requestClose(WindowSystem& system, WindowId id) {
        auto& fake = dynamic_cast<testing::FakeWindowSystem&>(system);
        ASSERT_TRUE(succeeds(fake.requestClose(id)));
    }

    static void key(WindowSystem& system, WindowId id, Key key, KeyModifiers modifiers, bool down,
                    bool repeat) {
        if (down) {
            inject(system,
                   KeyPressed{.window = id, .key = key, .modifiers = modifiers, .repeat = repeat});
        } else {
            inject(system, KeyReleased{.window = id, .key = key, .modifiers = modifiers});
        }
    }

    static void text(WindowSystem& system, WindowId id, const char* utf8) {
        inject(system, TextEntered{.window = id, .text = utf8});
    }

private:
    static constexpr PointerId kMouse{.value = 1};

    /// The next timestamp, shared by every event type so events never go back in time. (A static
    /// inside the inject template would be one counter per event type.)
    static InputTimestamp nextTime() {
        static InputTimestamp next{};
        next += InputTimestamp{1};
        return next;
    }

    template <typename Event>
    static void inject(WindowSystem& system, Event event) {
        event.time = nextTime();
        auto& fake = dynamic_cast<testing::FakeWindowSystem&>(system);
        ASSERT_TRUE(succeeds(fake.injectInput(std::move(event))));
    }
};

INSTANTIATE_TYPED_TEST_SUITE_P(Fake, InputSourceContract, FakeImplementations);

namespace {

TEST(FakeWindowSystem, AC6_RequestCloseOnUnknownIdIsNotFound) {
    testing::FakeWindowSystem fake;
    EXPECT_TRUE(failsWith(fake.requestClose(WindowId{.value = 999}), ErrorCode::NotFound));
    EXPECT_EQ(fake.pollEvents(), std::vector<WindowEvent>{});
}

TEST(FakeWindowSystem, RS7_UserResizeValidatesLikeSetSize) {
    testing::FakeWindowSystem fake;
    const WindowSize initial{.width = 100, .height = 100};
    const auto id = fake.createWindow({.title = "A", .size = initial});
    ASSERT_TRUE(succeeds(id));

    EXPECT_TRUE(failsWith(fake.userResize(WindowId{.value = 999}, {.width = 200, .height = 150}),
                          ErrorCode::NotFound));
    EXPECT_TRUE(
        failsWith(fake.userResize(*id, {.width = 0, .height = 150}), ErrorCode::InvalidArgument));
    EXPECT_TRUE(
        failsWith(fake.userResize(*id, {.width = 200, .height = -1}), ErrorCode::InvalidArgument));
    EXPECT_TRUE(succeeds(fake.userResize(*id, initial)));
    EXPECT_EQ(fake.pollEvents(), std::vector<WindowEvent>{});
    EXPECT_EQ(fake.size(*id), initial);
}

using std::chrono::milliseconds;
using std::chrono::seconds;

WindowDesc windowDesc() {
    return {.title = "A", .size = {.width = 100, .height = 100}};
}

TEST(FakeWindowSystem, FS1_DisplayScaleChangesPixelSize) {
    testing::FakeWindowSystem fake;
    const WindowSize size{.width = 100, .height = 80};
    const auto id = fake.createWindow({.title = "A", .size = size});
    ASSERT_TRUE(succeeds(id));
    EXPECT_EQ(fake.displayScale(*id), 1.0F);
    EXPECT_EQ(fake.pixelSize(*id), size);

    ASSERT_TRUE(succeeds(fake.changeDisplayScale(*id, 2.0F)));
    EXPECT_EQ(fake.pollEvents(),
              (std::vector<WindowEvent>{ScaleChanged{.window = *id, .scale = 2.0F}}));
    EXPECT_EQ(fake.displayScale(*id), 2.0F);
    EXPECT_EQ(fake.pixelSize(*id), (WindowSize{.width = 200, .height = 160}));

    ASSERT_TRUE(succeeds(fake.changeDisplayScale(*id, 2.0F)));
    EXPECT_EQ(fake.pollEvents(), std::vector<WindowEvent>{});

    const auto odd = fake.createWindow({.title = "B", .size = {.width = 101, .height = 80}});
    ASSERT_TRUE(succeeds(odd));
    ASSERT_TRUE(succeeds(fake.changeDisplayScale(*odd, 1.5F)));
    EXPECT_EQ(fake.pixelSize(*odd), (WindowSize{.width = 152, .height = 120}));
    EXPECT_EQ(fake.pollEvents(),
              (std::vector<WindowEvent>{ScaleChanged{.window = *odd, .scale = 1.5F}}));

    for (const float invalid : {0.0F, -1.0F, std::numeric_limits<float>::quiet_NaN(),
                                std::numeric_limits<float>::infinity()}) {
        EXPECT_TRUE(failsWith(fake.changeDisplayScale(*id, invalid), ErrorCode::InvalidArgument))
            << invalid;
    }
    EXPECT_TRUE(
        failsWith(fake.changeDisplayScale(WindowId{.value = 999}, 2.0F), ErrorCode::NotFound));
    EXPECT_EQ(fake.pollEvents(), std::vector<WindowEvent>{});
    EXPECT_EQ(fake.displayScale(*id), 2.0F);
}

TEST(FakeWindowSystem, FS2_ScaleChangesAreCoalescedAndDropped) {
    testing::FakeWindowSystem fake;
    const auto a = fake.createWindow({.title = "A", .size = {.width = 100, .height = 80}});
    const auto b = fake.createWindow({.title = "B", .size = {.width = 100, .height = 80}});
    ASSERT_TRUE(succeeds(a));
    ASSERT_TRUE(succeeds(b));

    ASSERT_TRUE(succeeds(fake.changeDisplayScale(*a, 2.0F)));
    ASSERT_TRUE(succeeds(fake.changeDisplayScale(*a, 3.0F)));
    EXPECT_EQ(fake.pollEvents(),
              (std::vector<WindowEvent>{ScaleChanged{.window = *a, .scale = 3.0F}}));

    ASSERT_TRUE(succeeds(fake.changeDisplayScale(*b, 2.0F)));
    ASSERT_TRUE(succeeds(fake.destroyWindow(*b)));
    EXPECT_EQ(fake.pollEvents(), std::vector<WindowEvent>{});
}

TEST(FakeWindowSystem, FS3_FramebufferFollowsPixelSize) {
    testing::FakeWindowSystem fake;
    const auto id = fake.createWindow({.title = "A", .size = {.width = 4, .height = 3}});
    ASSERT_TRUE(succeeds(id));
    const auto allBlack = [](const Image& image) {
        return std::ranges::all_of(image.pixels(),
                                   [](Pixel pixel) { return pixel == kOpaqueBlack; });
    };

    const Expected<Image> initial = fake.framebuffer(*id);
    ASSERT_TRUE(succeeds(initial));
    EXPECT_EQ(initial->width(), 4U);
    EXPECT_EQ(initial->height(), 3U);
    EXPECT_TRUE(allBlack(*initial));

    ASSERT_TRUE(succeeds(fake.presentImage(
        *id, makeImage(4, 3, [](std::uint32_t, std::uint32_t) { return kOpaqueWhite; }))));
    ASSERT_TRUE(succeeds(fake.changeDisplayScale(*id, 2.0F)));
    const Expected<Image> scaled = fake.framebuffer(*id);
    ASSERT_TRUE(succeeds(scaled));
    EXPECT_EQ(scaled->width(), 8U);
    EXPECT_EQ(scaled->height(), 6U);
    EXPECT_TRUE(allBlack(*scaled));

    EXPECT_TRUE(failsWith(fake.framebuffer(WindowId{.value = 999}), ErrorCode::NotFound));
}

TEST(FakeWindowSystem, FI1_InjectRequiresALiveWindow) {
    testing::FakeWindowSystem fake;
    const auto live = fake.createWindow(windowDesc());
    ASSERT_TRUE(succeeds(live));
    const auto destroyed = fake.createWindow(windowDesc());
    ASSERT_TRUE(succeeds(destroyed));
    ASSERT_TRUE(succeeds(fake.destroyWindow(*destroyed)));
    for (const WindowId gone : {*destroyed, WindowId{.value = 999}}) {
        EXPECT_TRUE(failsWith(fake.injectInput(PointerMoved{.window = gone}), ErrorCode::NotFound));
    }
    EXPECT_EQ(fake.pollInput(), std::vector<RawInputEvent>{});

    const RawInputEvent move = PointerMoved{.window = *live, .position = {.x = 1.0F, .y = 2.0F}};
    EXPECT_TRUE(succeeds(fake.injectInput(move)));
    EXPECT_EQ(fake.pollInput(), std::vector<RawInputEvent>{move});
}

TEST(FakeWindowSystem, AC5_WaitAdvancesClockByTimeout) {
    testing::FakeClock clock;
    testing::FakeWindowSystem windows{clock};
    const Clock::TimePoint start = clock.now();

    EXPECT_EQ(windows.waitEvents(milliseconds{100}), std::vector<WindowEvent>{});
    EXPECT_EQ(clock.now() - start, milliseconds{100});
    EXPECT_EQ(windows.waitEvents(milliseconds{0}), std::vector<WindowEvent>{});
    EXPECT_EQ(windows.waitEvents(milliseconds{-5}), std::vector<WindowEvent>{});
    EXPECT_EQ(clock.now() - start, milliseconds{100});
}

TEST(FakeWindowSystem, AC6_PendingEventsReturnWithoutWaiting) {
    testing::FakeClock clock;
    testing::FakeWindowSystem windows{clock};
    int hookCalls = 0;
    windows.setWaitHook([&hookCalls] { ++hookCalls; });
    const Expected<WindowId> id = windows.createWindow(windowDesc());
    ASSERT_TRUE(succeeds(id));
    ASSERT_TRUE(succeeds(windows.requestClose(*id)));
    const Clock::TimePoint start = clock.now();

    EXPECT_EQ(windows.waitEvents(milliseconds{100}),
              std::vector<WindowEvent>{CloseRequested{.window = *id}});
    EXPECT_EQ(clock.now(), start);
    EXPECT_EQ(hookCalls, 0);
}

TEST(FakeWindowSystem, AC7_WaitHookCanDeliverAnEvent) {
    testing::FakeClock clock;
    testing::FakeWindowSystem windows{clock};
    const Expected<WindowId> id = windows.createWindow(windowDesc());
    ASSERT_TRUE(succeeds(id));
    int hookCalls = 0;
    windows.setWaitHook([&] {
        ++hookCalls;
        EXPECT_TRUE(succeeds(windows.requestClose(*id)));
    });
    const Clock::TimePoint start = clock.now();

    EXPECT_EQ(windows.waitEvents(milliseconds{100}),
              std::vector<WindowEvent>{CloseRequested{.window = *id}});
    EXPECT_EQ(clock.now(), start);
    EXPECT_EQ(hookCalls, 1);
}

TEST(FakeWindowSystem, WakeEndsOneWait) {
    testing::FakeClock clock;
    testing::FakeWindowSystem windows{clock};
    const auto start = clock.now();
    windows.wake();
    EXPECT_TRUE(windows.waitEvents(std::chrono::seconds{1}).empty());
    EXPECT_EQ(clock.now(), start) << "woken before the wait";
    windows.setWaitHook([&windows] { windows.wake(); });
    EXPECT_TRUE(windows.waitEvents(std::chrono::seconds{1}).empty());
    EXPECT_EQ(clock.now(), start) << "woken during the wait";
    windows.setWaitHook({});
    EXPECT_TRUE(windows.waitEvents(std::chrono::seconds{1}).empty());
    EXPECT_EQ(clock.now(), start + std::chrono::seconds{1});
}

TEST(FakeWindowSystem, AM1_PendingInputEndsTheWait) {
    {
        testing::FakeClock clock;
        testing::FakeWindowSystem windows{clock};
        int hookCalls = 0;
        windows.setWaitHook([&hookCalls] { ++hookCalls; });
        const Expected<WindowId> id = windows.createWindow(windowDesc());
        ASSERT_TRUE(succeeds(id));
        static_cast<void>(windows.pollEvents());
        ASSERT_TRUE(succeeds(windows.injectInput(PointerMoved{.window = *id})));
        const Clock::TimePoint start = clock.now();

        EXPECT_EQ(windows.waitEvents(milliseconds{100}), std::vector<WindowEvent>{});
        EXPECT_EQ(clock.now(), start);
        EXPECT_EQ(hookCalls, 0);
    }
    {
        testing::FakeClock clock;
        testing::FakeWindowSystem windows{clock};
        const Expected<WindowId> id = windows.createWindow(windowDesc());
        ASSERT_TRUE(succeeds(id));
        static_cast<void>(windows.pollEvents());
        int hookCalls = 0;
        windows.setWaitHook([&] {
            ++hookCalls;
            EXPECT_TRUE(succeeds(windows.injectInput(PointerMoved{.window = *id})));
        });
        const Clock::TimePoint start = clock.now();

        EXPECT_EQ(windows.waitEvents(milliseconds{100}), std::vector<WindowEvent>{});
        EXPECT_EQ(clock.now(), start);
        EXPECT_EQ(hookCalls, 1);
    }
}

TEST(FakeWindowSystem, PopupsBelongToTheirParentAndGoWithIt) {
    testing::FakeWindowSystem windows;
    const Expected<WindowId> parent = windows.createWindow(windowDesc());
    ASSERT_TRUE(succeeds(parent));
    const PopupPlacement placement{.parent = *parent, .x = 10, .y = 20, .kind = PopupKind::Menu};
    const Expected<WindowId> menu =
        windows.createWindow(WindowDesc{.size = {.width = 50, .height = 40}, .popup = placement});
    ASSERT_TRUE(succeeds(menu));
    EXPECT_EQ(windows.popup(*menu).value_or(std::nullopt), placement);
    EXPECT_EQ(windows.popup(*parent).value_or(placement), std::nullopt);
    EXPECT_EQ(windows.position(*menu).value_or(ScreenPoint{}), (ScreenPoint{.x = 10, .y = 20}))
        << "from its parent";
    ASSERT_TRUE(succeeds(windows.setPosition(*menu, {.x = 5, .y = 6})));
    EXPECT_EQ(windows.popup(*menu).value_or(std::nullopt).value_or(PopupPlacement{}).x, 5);

    const Expected<WindowId> submenu = windows.createWindow(WindowDesc{
        .size = {.width = 50, .height = 40},
        .popup = PopupPlacement{.parent = *menu, .x = 50, .y = 0, .kind = PopupKind::Menu}});
    ASSERT_TRUE(succeeds(submenu));
    const Expected<WindowId> other = windows.createWindow(windowDesc());
    ASSERT_TRUE(succeeds(other));
    ASSERT_TRUE(succeeds(windows.destroyWindow(*parent)));
    EXPECT_EQ(windows.windows(), std::vector<WindowId>{*other}) << "its popups, and theirs, went";
}

TEST(FakeWindowSystem, PopupsAreChecked) {
    testing::FakeWindowSystem windows;
    const Expected<WindowId> parent = windows.createWindow(windowDesc());
    ASSERT_TRUE(succeeds(parent));
    const auto popup = [&windows](const WindowDesc& desc) -> std::optional<ErrorCode> {
        const Expected<WindowId> made = windows.createWindow(desc);
        if (made) {
            return std::nullopt;
        }
        return made.error().code();
    };
    const PopupPlacement placement{.parent = *parent, .x = 0, .y = 0, .kind = PopupKind::Tooltip};
    constexpr WindowSize kSize{.width = 10, .height = 10};
    EXPECT_EQ(
        popup({.size = kSize,
               .popup =
                   PopupPlacement{
                       .parent = WindowId{.value = 99}, .x = 0, .y = 0, .kind = PopupKind::Menu}}),
        ErrorCode::NotFound);
    EXPECT_EQ(popup({.size = kSize, .position = ScreenPoint{}, .popup = placement}),
              ErrorCode::InvalidArgument);
    EXPECT_EQ(popup({.size = kSize, .resizable = true, .popup = placement}),
              ErrorCode::InvalidArgument);
    windows.setPopups(false);
    EXPECT_EQ(popup({.size = kSize, .popup = placement}), ErrorCode::Unavailable);
}

TEST(FakeWindowSystem, RecordsTheTextInputAreaAndCancelledCompositions) {
    testing::FakeWindowSystem windows;
    const Expected<WindowId> id = windows.createWindow(windowDesc());
    ASSERT_TRUE(id.has_value());
    EXPECT_EQ(windows.textInputArea(*id).value_or(Rect{}), std::nullopt);
    const Rect area{.origin = {.x = 4.0F, .y = 5.0F}, .size = {.width = 1.0F, .height = 9.0F}};
    EXPECT_TRUE(windows.setTextInputArea(*id, area).has_value());
    EXPECT_EQ(windows.textInputArea(*id).value_or(std::nullopt), area);
    EXPECT_TRUE(windows.cancelComposition(*id).has_value());
    EXPECT_EQ(windows.cancelledCompositions(*id).value_or(-1), 1);

    const WindowId unknown{.value = 99};
    EXPECT_FALSE(windows.setTextInputArea(unknown, area).has_value());
    EXPECT_FALSE(windows.cancelComposition(unknown).has_value());
    EXPECT_FALSE(windows.textInputArea(unknown).has_value());
}

TEST(FakeWindowSystem, CU2_RecordsTheLastCursorPerWindow) {
    testing::FakeWindowSystem windows;
    const Expected<WindowId> first = windows.createWindow(windowDesc());
    const Expected<WindowId> second = windows.createWindow(windowDesc());
    ASSERT_TRUE(succeeds(first));
    ASSERT_TRUE(succeeds(second));
    EXPECT_EQ(windows.cursor(*first).value_or(CursorShape::Move), CursorShape::Arrow);
    EXPECT_EQ(windows.cursorChanges(*first).value_or(-1), 0);

    ASSERT_TRUE(succeeds(windows.setCursor(*first, CursorShape::ResizeVertical)));
    ASSERT_TRUE(succeeds(windows.setCursor(*first, CursorShape::IBeam)));

    EXPECT_EQ(windows.cursor(*first).value_or(CursorShape::Move), CursorShape::IBeam);
    EXPECT_EQ(windows.cursorChanges(*first).value_or(-1), 2);
    EXPECT_EQ(windows.cursor(*second).value_or(CursorShape::Move), CursorShape::Arrow);
    EXPECT_EQ(windows.cursorChanges(*second).value_or(-1), 0);
    EXPECT_TRUE(failsWith(windows.cursor(WindowId{.value = 99}), ErrorCode::NotFound));
}

TEST(FakeWindowSystem, PO4_DefaultPositionsCascadeAndUserMovesAreReported) {
    using Fake = testing::FakeWindowSystem;
    Fake windows;
    const Expected<WindowId> first = windows.createWindow(windowDesc());
    WindowDesc placedDesc = windowDesc();
    placedDesc.position = ScreenPoint{.x = 5, .y = 6};
    const Expected<WindowId> placed = windows.createWindow(placedDesc);
    const Expected<WindowId> second = windows.createWindow(windowDesc());
    ASSERT_TRUE(succeeds(first));
    ASSERT_TRUE(succeeds(placed));
    ASSERT_TRUE(succeeds(second));
    EXPECT_EQ(windows.position(*first).value_or(ScreenPoint{}), Fake::kDefaultPosition);
    EXPECT_EQ(windows.position(*placed).value_or(ScreenPoint{}), (ScreenPoint{.x = 5, .y = 6}));
    EXPECT_EQ(windows.position(*second).value_or(ScreenPoint{}),
              (ScreenPoint{.x = Fake::kDefaultPosition.x + Fake::kCascade,
                           .y = Fake::kDefaultPosition.y + Fake::kCascade}));

    ASSERT_TRUE(succeeds(windows.userMove(*first, ScreenPoint{.x = -40, .y = 700})));

    EXPECT_EQ(windows.position(*first).value_or(ScreenPoint{}), (ScreenPoint{.x = -40, .y = 700}));
    EXPECT_EQ(windows.pollEvents(), std::vector<WindowEvent>{});
    EXPECT_TRUE(
        failsWith(windows.userMove(WindowId{.value = 99}, ScreenPoint{}), ErrorCode::NotFound));
}

TEST(FakeWindowSystem, AC8_UsesInjectedOrOwnClock) {
    testing::FakeClock external{Clock::TimePoint{} + seconds{1}};
    testing::FakeWindowSystem withExternal{external};
    EXPECT_EQ(&withExternal.clock(), &external);
    EXPECT_EQ(withExternal.waitEvents(milliseconds{20}), std::vector<WindowEvent>{});
    EXPECT_EQ(external.now(), Clock::TimePoint{} + seconds{1} + milliseconds{20});

    testing::FakeWindowSystem withOwn;
    EXPECT_EQ(withOwn.clock().now(), Clock::TimePoint{});
    EXPECT_EQ(withOwn.waitEvents(milliseconds{30}), std::vector<WindowEvent>{});
    EXPECT_EQ(withOwn.clock().now(), Clock::TimePoint{} + milliseconds{30});
}

} // namespace

} // namespace coil::platform
