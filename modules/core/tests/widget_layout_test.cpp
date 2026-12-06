// SPEC-0037: widget layout through modifier chains.
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <ostream>
#include <utility>

namespace coil::foundation {
inline namespace {

// Readable failure messages (test-only; GoogleTest uses operator<<).
std::ostream& operator<<(std::ostream& os, Size size) {
    return os << "Size{" << size.width << ", " << size.height << "}";
}

std::ostream& operator<<(std::ostream& os, Rect rect) {
    return os << "Rect{" << rect.origin.x << ", " << rect.origin.y << ", " << rect.size.width
              << ", " << rect.size.height << "}";
}

} // namespace
} // namespace coil::foundation

namespace {

using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Expected;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::BoxConstraints;
using coil::layout::center;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::layout::padding;
using coil::layout::weight;

Size dims(float width, float height) {
    return Size{.width = width, .height = height};
}

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

BoxConstraints constraints(float minWidth, float maxWidth, float minHeight, float maxHeight) {
    const Expected<BoxConstraints> result =
        BoxConstraints::create(minWidth, maxWidth, minHeight, maxHeight);
    EXPECT_TRUE(result.has_value());
    return result.value_or(BoxConstraints{});
}

BoxConstraints loose(float width, float height) {
    return constraints(0.0F, width, 0.0F, height);
}

/// A widget with the default (stack) layout, defined outside `core`.
class Probe final : public Widget {
public:
    explicit Probe(UiContext& ui)
        : Widget(ui) {}
};

/// A custom leaf widget that measures itself as 30x10 (rule 5).
class Fixed final : public Widget {
public:
    explicit Fixed(UiContext& ui)
        : Widget(ui) {}

protected:
    [[nodiscard]] Size measureContent(const BoxConstraints& constraints) override {
        return constraints.constrain(dims(30.0F, 10.0F));
    }

    void arrangeContent(Rect /*contentBounds*/) override {}
};

/// Sets `widget`'s modifiers, failing the test if the chain is rejected.
template <typename W>
W& modified(W& widget, ModifierChain chain) {
    const Expected<void> result = widget.setModifiers(std::move(chain));
    EXPECT_TRUE(result.has_value()) << "setModifiers failed";
    return widget;
}

/// A new Probe child of `parent` with `chain`.
Widget& addProbe(Widget& parent, UiContext& ui, ModifierChain chain = {}) {
    return modified(parent.addChild(std::make_unique<Probe>(ui)), std::move(chain));
}

/// A chain asking for exactly `width` x `height`.
ModifierChain sized(float width, float height) {
    return ModifierChain{}.then(coil::layout::size(dims(width, height)));
}

/// center() then size(40 x 20).
ModifierChain centered40x20() {
    return ModifierChain{}.then(center()).then(coil::layout::size(dims(40.0F, 20.0F)));
}

/// Lays out `root` at `size`, failing the test on error.
void layOut(Widget& root, Size size) {
    const Expected<void> result = layoutRoot(root, size);
    EXPECT_TRUE(result.has_value()) << "layoutRoot failed";
}

TEST(WidgetLayout, AC1_WidgetIsALayoutRoot) {
    UiContext ui;
    Probe probe{ui};
    static_cast<void>(modified(probe, ModifierChain{}.then(padding(10.0F))));
    layOut(probe, dims(200.0F, 100.0F));
    EXPECT_EQ(probe.bounds(), rect(0.0F, 0.0F, 200.0F, 100.0F));
    EXPECT_EQ(probe.contentBounds(), rect(10.0F, 10.0F, 180.0F, 80.0F));
}

TEST(WidgetLayout, AC2_ChildlessWidgetTakesItsMinimum) {
    UiContext ui;
    Probe probe{ui};
    EXPECT_EQ(probe.measure(loose(200.0F, 100.0F)), dims(0.0F, 0.0F));
    EXPECT_EQ(probe.measure(constraints(50.0F, 200.0F, 20.0F, 100.0F)), dims(50.0F, 20.0F));
}

TEST(WidgetLayout, AC3_LargestChildSizesTheStack) {
    UiContext ui;
    Probe probe{ui};
    static_cast<void>(addProbe(probe, ui, sized(60.0F, 30.0F)));
    static_cast<void>(addProbe(probe, ui, sized(40.0F, 50.0F)));
    EXPECT_EQ(probe.measure(loose(200.0F, 100.0F)), dims(60.0F, 50.0F));
    EXPECT_EQ(probe.measure(loose(50.0F, 100.0F)), dims(50.0F, 50.0F));
}

TEST(WidgetLayout, AC4_ChildrenFillTheContentRect) {
    UiContext ui;
    Probe root{ui};
    static_cast<void>(modified(root, ModifierChain{}.then(padding(10.0F))));
    const Widget& a = addProbe(root, ui);
    Widget& b = addProbe(root, ui, centered40x20());
    const Widget& b1 = addProbe(b, ui);
    layOut(root, dims(200.0F, 100.0F));
    EXPECT_EQ(a.bounds(), rect(10.0F, 10.0F, 180.0F, 80.0F));
    EXPECT_EQ(b.contentBounds(), rect(80.0F, 40.0F, 40.0F, 20.0F));
    EXPECT_EQ(b1.bounds(), rect(80.0F, 40.0F, 40.0F, 20.0F));
}

TEST(WidgetLayout, AC5_CustomWidgetMeasuresItself) {
    UiContext ui;
    Probe root{ui};
    const Fixed& child =
        modified(root.addChild(std::make_unique<Fixed>(ui)), ModifierChain{}.then(center()));
    layOut(root, dims(200.0F, 100.0F));
    EXPECT_EQ(child.contentBounds(), rect(85.0F, 45.0F, 30.0F, 10.0F));

    Fixed alone{ui};
    EXPECT_EQ(alone.measure(loose(200.0F, 100.0F)), dims(30.0F, 10.0F));
}

TEST(WidgetLayout, AC6_StackIgnoresParentData) {
    UiContext ui;
    Probe plainRoot{ui};
    Probe weightedRoot{ui};
    const Widget& plain = addProbe(plainRoot, ui, centered40x20());
    const Widget& weighted = addProbe(weightedRoot, ui, centered40x20().then(weight(2.0F)));
    layOut(plainRoot, dims(200.0F, 100.0F));
    layOut(weightedRoot, dims(200.0F, 100.0F));
    // Control: the plain child is really placed, so two unplaced children can't pass.
    ASSERT_EQ(plain.contentBounds(), rect(80.0F, 40.0F, 40.0F, 20.0F));
    EXPECT_EQ(weighted.bounds(), plain.bounds());
    EXPECT_EQ(weighted.contentBounds(), plain.contentBounds());
}

TEST(WidgetLayout, AC7_LayoutFollowsTreeChanges) {
    UiContext ui;
    Probe probe{ui};
    Widget& wide = addProbe(probe, ui, sized(60.0F, 30.0F));
    static_cast<void>(addProbe(probe, ui, sized(40.0F, 50.0F)));
    probe.removeChild(wide);
    EXPECT_EQ(probe.measure(loose(200.0F, 100.0F)), dims(40.0F, 50.0F));
    static_cast<void>(
        modified(probe.insertChild(0, std::make_unique<Probe>(ui)), sized(70.0F, 10.0F)));
    EXPECT_EQ(probe.measure(loose(200.0F, 100.0F)), dims(70.0F, 50.0F));
}

} // namespace
