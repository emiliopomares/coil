// SPEC-0040: hit testing.
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>

#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <thread>
#include <utility>

namespace {

using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Expected;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::align;
using coil::layout::Alignment;
using coil::layout::BoxConstraints;
using coil::layout::center;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;

Size dims(float width, float height) {
    return Size{.width = width, .height = height};
}

Point at(float x, float y) {
    return Point{.x = x, .y = y};
}

/// A widget with the default hit shape (its content rectangle).
class Probe final : public Widget {
public:
    explicit Probe(UiContext& ui)
        : Widget(ui) {}
};

/// Hit only inside the circle inscribed in its content rectangle.
class Disc final : public Widget {
public:
    explicit Disc(UiContext& ui)
        : Widget(ui) {}

protected:
    [[nodiscard]] bool hitTest(Point position) const override {
        const Rect content = contentBounds();
        const float radius = content.size.width / 2.0F;
        const float dx = position.x - (content.left() + radius);
        const float dy = position.y - (content.top() + radius);
        return (dx * dx) + (dy * dy) < radius * radius;
    }
};

/// Never hit itself: points fall through (its children are still hit).
class Glass final : public Widget {
public:
    explicit Glass(UiContext& ui)
        : Widget(ui) {}

protected:
    [[nodiscard]] bool hitTest(Point /*position*/) const override { return false; }
};

/// A container that places its only child at (150, 0, 100, 100), whatever its own bounds.
class Offset final : public Widget {
public:
    explicit Offset(UiContext& ui)
        : Widget(ui) {}

protected:
    [[nodiscard]] Size measureContent(const BoxConstraints& constraints) override {
        return constraints.constrain(dims(0.0F, 0.0F));
    }

    void arrangeContent(Rect /*contentBounds*/) override {
        childAt(0).arrange(
            Rect{.origin = {.x = 150.0F, .y = 0.0F}, .size = {.width = 100.0F, .height = 100.0F}});
    }
};

/// Sets `widget`'s modifiers, failing the test if the chain is rejected.
template <typename W>
W& modified(W& widget, ModifierChain chain) {
    const Expected<void> result = widget.setModifiers(std::move(chain));
    EXPECT_TRUE(result.has_value()) << "setModifiers failed";
    return widget;
}

/// center() then size(width x height).
ModifierChain centered(float width, float height) {
    return ModifierChain{}.then(center()).then(coil::layout::size(dims(width, height)));
}

/// Lays out `root` at 200 x 100, failing the test on error.
void layOut(Widget& root) {
    const Expected<void> result = layoutRoot(root, dims(200.0F, 100.0F));
    EXPECT_TRUE(result.has_value()) << "layoutRoot failed";
}

TEST(HitTest, AC1_BoundsAreHalfOpen) {
    UiContext ui;
    Probe probe{ui};
    layOut(probe);
    EXPECT_EQ(probe.findWidgetAt(at(10.0F, 10.0F)), &probe);
    EXPECT_EQ(probe.findWidgetAt(at(199.5F, 99.5F)), &probe);
    EXPECT_EQ(probe.findWidgetAt(at(200.0F, 50.0F)), nullptr);
    EXPECT_EQ(probe.findWidgetAt(at(50.0F, 100.0F)), nullptr);
    EXPECT_EQ(probe.findWidgetAt(at(-1.0F, 0.0F)), nullptr);
}

TEST(HitTest, AC2_LaterChildIsOnTop) {
    UiContext ui;
    Probe root{ui};
    static_cast<void>(
        modified(root.addChild(std::make_unique<Probe>(ui)), centered(100.0F, 50.0F)));
    const Widget& b = modified(root.addChild(std::make_unique<Probe>(ui)), centered(100.0F, 50.0F));
    layOut(root);
    EXPECT_EQ(root.findWidgetAt(at(100.0F, 50.0F)), &b);
    EXPECT_EQ(root.findWidgetAt(at(5.0F, 5.0F)), &root);
}

TEST(HitTest, AC3_DeepestWidgetWins) {
    UiContext ui;
    Probe root{ui};
    Widget& a = modified(root.addChild(std::make_unique<Probe>(ui)), centered(100.0F, 50.0F));
    const Widget& a1 = modified(a.addChild(std::make_unique<Probe>(ui)), centered(20.0F, 20.0F));
    layOut(root);
    EXPECT_EQ(root.findWidgetAt(at(100.0F, 50.0F)), &a1);
    EXPECT_EQ(root.findWidgetAt(at(60.0F, 30.0F)), &a);
    EXPECT_EQ(root.findWidgetAt(at(5.0F, 5.0F)), &root);
}

TEST(HitTest, AC4_CustomHitShape) {
    UiContext ui;
    Probe root{ui};
    const Disc& disc = modified(root.addChild(std::make_unique<Disc>(ui)),
                                ModifierChain{}
                                    .then(align(Alignment{.horizontal = -1.0F, .vertical = -1.0F}))
                                    .then(coil::layout::size(dims(100.0F, 100.0F))));
    layOut(root);
    EXPECT_EQ(root.findWidgetAt(at(50.0F, 50.0F)), &disc);
    EXPECT_EQ(root.findWidgetAt(at(5.0F, 5.0F)), &root);
    EXPECT_EQ(root.findWidgetAt(at(150.0F, 50.0F)), &root);
}

TEST(HitTest, AC5_PassThroughWidget) {
    UiContext ui;
    Probe root{ui};
    Glass& glass = root.addChild(std::make_unique<Glass>(ui));
    const Widget& c = modified(glass.addChild(std::make_unique<Probe>(ui)), centered(20.0F, 20.0F));
    layOut(root);
    EXPECT_EQ(root.findWidgetAt(at(100.0F, 50.0F)), &c);
    EXPECT_EQ(root.findWidgetAt(at(5.0F, 5.0F)), &root);
}

/// Claims every point left of x = 30 ahead of its children (SPEC-0040 rule 3a).
class Grabber final : public Widget {
public:
    explicit Grabber(UiContext& ui)
        : Widget(ui) {}

protected:
    [[nodiscard]] bool hitTestBeforeChildren(Point position) const override {
        return position.x < 30.0F;
    }
};

TEST(HitTest, R3a_AWidgetCanClaimPointsOverItsChildren) {
    UiContext ui;
    Probe root{ui};
    Grabber& grabber = root.addChild(std::make_unique<Grabber>(ui));
    const Probe& child = grabber.addChild(std::make_unique<Probe>(ui)); // fills the grabber
    layOut(root);
    EXPECT_EQ(root.findWidgetAt(at(10.0F, 50.0F)), &grabber);
    EXPECT_EQ(root.findWidgetAt(at(100.0F, 50.0F)), &child);
}

TEST(HitTest, AC6_ClippedByAncestors) {
    UiContext ui;
    Offset root{ui};
    const Probe& child = root.addChild(std::make_unique<Probe>(ui));
    layOut(root);
    EXPECT_EQ(root.findWidgetAt(at(175.0F, 50.0F)), &child);
    EXPECT_EQ(root.findWidgetAt(at(225.0F, 50.0F)), nullptr);
}

TEST(HitTest, AC7_InvalidPointsAndUnlaidWidgets) {
    UiContext ui;
    Probe probe{ui};
    layOut(probe);
    // Control: a valid point hits, so an implementation that never hits can't pass.
    ASSERT_EQ(probe.findWidgetAt(at(10.0F, 10.0F)), &probe);
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInf = std::numeric_limits<float>::infinity();
    EXPECT_EQ(probe.findWidgetAt(at(kNaN, 10.0F)), nullptr);
    EXPECT_EQ(probe.findWidgetAt(at(10.0F, kNaN)), nullptr);
    EXPECT_EQ(probe.findWidgetAt(at(-kInf, 10.0F)), nullptr);
    EXPECT_EQ(probe.findWidgetAt(at(10.0F, kInf)), nullptr);

    Probe unlaid{ui};
    EXPECT_EQ(unlaid.findWidgetAt(at(0.0F, 0.0F)), nullptr);
}

TEST(HitTestDeathTest, AC8_OffThreadHitTestDies) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            UiContext ui;
            Probe probe{ui};
            const bool laidOut = layoutRoot(probe, dims(200.0F, 100.0F)).has_value();
            const Widget* hit = nullptr;
            std::thread other{[&] {
                if (laidOut) {
                    hit = probe.findWidgetAt(at(10.0F, 10.0F));
                }
            }};
            other.join();
        },
        "precondition failed");
}

} // namespace
