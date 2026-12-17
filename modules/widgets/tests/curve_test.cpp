// Curve: its value between, at and beyond its keys.
#include <coil/widgets/curve.hpp>

#include <gtest/gtest.h>

#include <vector>

namespace {

using coil::widgets::Curve;
using coil::widgets::CurveKey;
using coil::widgets::CurveShape;

TEST(Curve, GoesFromKeyToKeyInTheShapeOfTheFirst) {
    const Curve curve{{{.x = 0.0, .y = 1.0, .shape = CurveShape::Stepped, .slope = {}},
                       {.x = 2.0, .y = 3.0, .shape = CurveShape::Straight, .slope = {}},
                       {.x = 4.0, .y = 7.0, .shape = CurveShape::Smooth, .slope = 0.0},
                       {.x = 6.0, .y = 9.0, .shape = CurveShape::Smooth, .slope = 0.0}}};
    EXPECT_DOUBLE_EQ(curve.at(1.9), 1.0);
    EXPECT_DOUBLE_EQ(curve.at(2.0), 3.0);
    EXPECT_DOUBLE_EQ(curve.at(2.5), 4.0);
    EXPECT_DOUBLE_EQ(curve.at(5.0), 8.0) << "level at both ends, so halfway in the middle";
    EXPECT_LT(curve.at(4.2), 7.1) << "and slow to leave";
}

TEST(Curve, StaysAtItsEndsBeyondThemAndIsZeroWithoutKeys) {
    const Curve curve{{{.x = 1.0, .y = 5.0, .slope = {}}, {.x = 2.0, .y = 6.0, .slope = {}}}};
    EXPECT_DOUBLE_EQ(curve.at(-100.0), 5.0);
    EXPECT_DOUBLE_EQ(curve.at(100.0), 6.0);
    EXPECT_DOUBLE_EQ(Curve{}.at(3.0), 0.0);
}

[[nodiscard]] Curve climb() {
    return Curve{{{.x = 0.0, .y = 0.0, .slope = {}},
                  {.x = 1.0, .y = 0.1, .slope = {}},
                  {.x = 1.5, .y = 5.0, .slope = {}},
                  {.x = 3.0, .y = 5.0, .slope = {}}}};
}

TEST(Curve, SmoothStretchesNeverOvershoot) {
    const Curve curve = climb();
    double last = curve.at(0.0);
    for (int step = 1; step <= 300; ++step) {
        const double value = curve.at(step / 100.0);
        EXPECT_GE(value, last - 1.0E-12) << step;
        EXPECT_LE(value, 5.0 + 1.0E-12) << step;
        last = value;
    }
}

TEST(Curve, SmoothStretchesMeetWithoutACorner) {
    const Curve curve = climb();
    constexpr double kNear = 1.0E-6;
    for (const double side : {-kNear, kNear}) {
        EXPECT_NEAR((curve.at(1.0 + side) - curve.at(1.0)) / side, curve.slopeAt(1), 1.0E-3);
    }
    EXPECT_GT(curve.slopeAt(1), 0.0);
    EXPECT_DOUBLE_EQ(curve.slopeAt(2), 0.0) << "level from there on";
}

TEST(Curve, KeysStayInOrderAndOneXHasOneKey) {
    Curve curve{{{.x = 2.0, .y = 2.0, .slope = {}}, {.x = 0.0, .y = 0.0, .slope = {}}}};
    EXPECT_EQ(curve.add({.x = 1.0, .y = 5.0, .slope = {}}), 1U);
    EXPECT_EQ(curve.add({.x = 2.0, .y = 9.0, .slope = {}}), 2U);
    const std::vector<CurveKey> all{{.x = 0.0, .y = 0.0, .slope = {}},
                                    {.x = 1.0, .y = 5.0, .slope = {}},
                                    {.x = 2.0, .y = 9.0, .slope = {}}};
    EXPECT_EQ(curve.keys(), all);
    curve.remove(0);
    curve.set(0, {.x = 1.5, .y = 4.0, .slope = {}});
    EXPECT_DOUBLE_EQ(curve.at(0.0), 4.0);
    EXPECT_EQ(curve.keys().size(), 2U);
}

} // namespace
