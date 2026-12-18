// VirtualInput: injected events come after the real ones, once, and the hook runs first.
#include <coil/automation/virtual_input.hpp>
#include <coil/foundation/error.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/testing/fake_window_system.hpp>

#include <gtest/gtest.h>

#include <vector>

namespace {

using coil::platform::RawInputEvent;
using coil::platform::TextEntered;

TEST(VirtualInput, InjectedEventsFollowTheRealOnesOnce) {
    coil::platform::testing::FakeWindowSystem windows;
    const auto window = windows.createWindow({.title = "w", .size = {.width = 10, .height = 10}});
    ASSERT_TRUE(window.has_value());
    int polls = 0;
    coil::automation::VirtualInput input{windows, [&] { ++polls; }};
    ASSERT_TRUE(windows.injectInput(TextEntered{.window = *window, .text = "real"}).has_value());
    input.inject(TextEntered{.window = *window, .text = "virtual"});
    EXPECT_EQ(input.pollInput(),
              (std::vector<RawInputEvent>{TextEntered{.window = *window, .text = "real"},
                                          TextEntered{.window = *window, .text = "virtual"}}));
    EXPECT_EQ(input.pollInput(), std::vector<RawInputEvent>{});
    EXPECT_EQ(polls, 2);
}

TEST(VirtualInput, WhatTheHookInjectsComesInTheSamePoll) {
    coil::platform::testing::FakeWindowSystem windows;
    const auto window = windows.createWindow({.title = "w", .size = {.width = 10, .height = 10}});
    ASSERT_TRUE(window.has_value());
    coil::automation::VirtualInput* self = nullptr;
    coil::automation::VirtualInput input{
        windows, [&] { self->inject(TextEntered{.window = *window, .text = "x"}); }};
    self = &input;
    EXPECT_EQ(input.pollInput().size(), 1U);
}

} // namespace
