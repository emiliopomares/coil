// The viewport demo's selection rectangle: which presses start one, how it stretches, how it ends.
#include "box_select.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/menu_bar.hpp>

#include <gtest/gtest.h>

#include <optional>

namespace {

using coil::core::CaptureRequest;
using coil::core::Intent;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::platform::KeyModifiers;
using coil::platform::PointerButton;
using coil::platform::PointerId;
using viewport_demo::BoxSelect;

constexpr PointerId kMouse{.value = 1};
constexpr PointerId kOtherPointer{.value = 2};
constexpr Point kStart{.x = 300.0F, .y = 200.0F};

BoxSelect::Outcome send(BoxSelect& box, const Intent& intent) {
    return box.handle(coil::core::RoutedIntent{intent, coil::core::WidgetHandle{}});
}

BoxSelect::Outcome press(BoxSelect& box, KeyModifiers modifiers,
                         PointerButton button = PointerButton::Primary) {
    return send(
        box, coil::core::PointerDown{
                 .pointer = kMouse, .button = button, .position = kStart, .modifiers = modifiers});
}

KeyModifiers command() {
    return coil::platform::commandModifier();
}

KeyModifiers commandAndShift() {
    KeyModifiers held = coil::platform::commandModifier();
    held.shift = true;
    return held;
}

TEST(BoxSelect, APlainPressOrAnotherButtonIsLeftToTheCamera) {
    BoxSelect box;
    EXPECT_FALSE(press(box, {}).reply.isHandled());
    KeyModifiers shift;
    shift.shift = true;
    EXPECT_FALSE(press(box, shift).reply.isHandled()) << "Shift alone pans";
    EXPECT_FALSE(press(box, command(), PointerButton::Secondary).reply.isHandled());
    EXPECT_EQ(box.rect(), std::nullopt);
}

TEST(BoxSelect, ACommandPressCapturesAndTheRectangleStretchesFromItEitherWay) {
    BoxSelect box;
    const BoxSelect::Outcome down = press(box, command());
    EXPECT_TRUE(down.reply.isHandled());
    EXPECT_EQ(down.reply.captureRequest(), CaptureRequest::Capture);
    EXPECT_EQ(box.rect(), (Rect{.origin = kStart, .size = {}}));

    EXPECT_TRUE(send(box, coil::core::PointerMove{.pointer = kMouse,
                                                  .position = {.x = 200.0F, .y = 260.0F}})
                    .reply.isHandled());
    // Up and to the left of the press on x, below it on y.
    EXPECT_EQ(box.rect(), (Rect{.origin = {.x = 200.0F, .y = 200.0F},
                                .size = {.width = 100.0F, .height = 60.0F}}));
    EXPECT_FALSE(send(box, coil::core::PointerMove{.pointer = kOtherPointer,
                                                   .position = {.x = 0.0F, .y = 0.0F}})
                     .reply.isHandled())
        << "another pointer does not stretch it";
}

TEST(BoxSelect, ReleasingEndsItWithTheRectangleAndWhetherItAdds) {
    BoxSelect box;
    static_cast<void>(press(box, commandAndShift()));
    const BoxSelect::Outcome up =
        send(box, coil::core::PointerUp{.pointer = kMouse,
                                        .button = PointerButton::Primary,
                                        .position = {.x = 340.0F, .y = 150.0F}});
    EXPECT_EQ(up.reply.captureRequest(), CaptureRequest::Release);
    EXPECT_EQ(up.finished, (Rect{.origin = {.x = 300.0F, .y = 150.0F},
                                 .size = {.width = 40.0F, .height = 50.0F}}));
    EXPECT_TRUE(up.adds);
    EXPECT_EQ(box.rect(), std::nullopt);

    static_cast<void>(press(box, command()));
    EXPECT_FALSE(send(box, coil::core::PointerUp{.pointer = kMouse,
                                                 .button = PointerButton::Primary,
                                                 .position = kStart})
                     .adds);
}

} // namespace
