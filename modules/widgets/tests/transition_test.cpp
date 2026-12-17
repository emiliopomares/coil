// Transition: a value on its way to another.
#include <coil/platform/clock.hpp>
#include <coil/widgets/transition.hpp>

#include <gtest/gtest.h>

#include <chrono>

namespace {

using coil::platform::Clock;
using coil::widgets::Transition;
using std::chrono::milliseconds;

constexpr Clock::TimePoint kStart{std::chrono::hours{1}};

TEST(Transition, GoesFastAtFirstAndThenStays) {
    Transition value{10.0F};
    EXPECT_FLOAT_EQ(value.at(kStart), 10.0F);
    EXPECT_FALSE(value.isMoving(kStart));
    value.moveTo(20.0F, kStart, milliseconds{100});
    EXPECT_FLOAT_EQ(value.target(), 20.0F);
    EXPECT_FLOAT_EQ(value.at(kStart), 10.0F);
    EXPECT_FLOAT_EQ(value.at(kStart + milliseconds{50}), 18.75F);
    EXPECT_TRUE(value.isMoving(kStart + milliseconds{99}));
    EXPECT_FALSE(value.isMoving(kStart + milliseconds{100}));
    EXPECT_FLOAT_EQ(value.at(kStart + milliseconds{500}), 20.0F);
}

TEST(Transition, TurnsBackFromWhereItIs) {
    Transition value{0.0F};
    value.moveTo(8.0F, kStart, milliseconds{100});
    value.moveTo(0.0F, kStart + milliseconds{50}, milliseconds{100});
    EXPECT_FLOAT_EQ(value.at(kStart + milliseconds{50}), 7.0F);
    EXPECT_FLOAT_EQ(value.at(kStart + milliseconds{150}), 0.0F);
}

TEST(Transition, WithoutTimeOrWithAJumpItIsThereAtOnce) {
    Transition value{1.0F};
    value.moveTo(2.0F, kStart, milliseconds{0});
    EXPECT_FLOAT_EQ(value.at(kStart), 2.0F);
    value.moveTo(9.0F, kStart, milliseconds{100});
    value.jumpTo(3.0F);
    EXPECT_FLOAT_EQ(value.at(kStart), 3.0F);
}

} // namespace
