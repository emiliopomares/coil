// SPEC-0038: widget paint traversal.
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <ostream>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace coil::render {
inline namespace {

// Readable failure messages (test-only; GoogleTest uses operator<<).
std::ostream& operator<<(std::ostream& os, foundation::Rect rect) {
    return os << "(" << rect.origin.x << ", " << rect.origin.y << ", " << rect.size.width << ", "
              << rect.size.height << ")";
}

std::ostream& operator<<(std::ostream& out, const DrawList& list) {
    std::ostream* const os = &out;
    *os << "\n";
    for (const DrawCommand& command : list.commands()) {
        std::visit(
            [os](const auto& value) {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, PushClip>) {
                    *os << "  PushClip" << value.rect << "\n";
                } else if constexpr (std::is_same_v<T, PopClip>) {
                    *os << "  PopClip\n";
                } else if constexpr (std::is_same_v<T, FillRect>) {
                    const Color* color = std::get_if<Color>(&value.paint);
                    *os << "  FillRect" << value.rect << " rgb ("
                        << (color != nullptr ? color->r : -1.0F) << ", "
                        << (color != nullptr ? color->g : -1.0F) << ", "
                        << (color != nullptr ? color->b : -1.0F) << ")\n";
                } else {
                    *os << "  (other command)\n";
                }
            },
            command);
    }
    return out;
}

} // namespace
} // namespace coil::render

namespace {

using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Expected;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::center;
using coil::layout::layoutRoot;
using coil::layout::ModifierChain;
using coil::layout::padding;
using coil::render::Color;
using coil::render::DrawCommand;
using coil::render::DrawList;
using coil::render::FillRect;
using coil::render::Painter;
using coil::render::PopClip;
using coil::render::PushClip;

constexpr Color kRed{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
constexpr Color kGreen{.r = 0.0F, .g = 1.0F, .b = 0.0F, .a = 1.0F};
constexpr Color kBlue{.r = 0.0F, .g = 0.0F, .b = 1.0F, .a = 1.0F};

Size dims(float width, float height) {
    return Size{.width = width, .height = height};
}

Rect rect(float x, float y, float width, float height) {
    return Rect{.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

DrawCommand push(float x, float y, float width, float height) {
    return PushClip{.rect = rect(x, y, width, height)};
}

DrawCommand pop() {
    return PopClip{};
}

DrawCommand fill(float x, float y, float width, float height, Color color) {
    return FillRect{.rect = rect(x, y, width, height), .paint = color};
}

DrawList listOf(std::initializer_list<DrawCommand> commands) {
    DrawList list;
    for (const DrawCommand& command : commands) {
        list.append(command);
    }
    return list;
}

/// A widget with the default paint (nothing).
class Probe final : public Widget {
public:
    explicit Probe(UiContext& ui)
        : Widget(ui) {}
};

/// Fills its content rectangle with one colour.
class Swatch final : public Widget {
public:
    Swatch(UiContext& ui, Color color)
        : Widget(ui)
        , m_color{color} {}

protected:
    void paint(Painter& painter) const override { painter.fillRect(contentBounds(), m_color); }

private:
    Color m_color;
};

/// Opens a clip and never closes it.
class Leaky final : public Widget {
public:
    explicit Leaky(UiContext& ui)
        : Widget(ui) {}

protected:
    void paint(Painter& painter) const override {
        painter.pushClip(rect(5.0F, 5.0F, 10.0F, 10.0F));
    }
};

/// Closes two clips it never opened.
class Popper final : public Widget {
public:
    explicit Popper(UiContext& ui)
        : Widget(ui) {}

protected:
    void paint(Painter& painter) const override {
        painter.popClip();
        painter.popClip();
    }
};

/// Sets `widget`'s modifiers, failing the test if the chain is rejected.
template <typename W>
W& modified(W& widget, ModifierChain chain) {
    const Expected<void> result = widget.setModifiers(std::move(chain));
    EXPECT_TRUE(result.has_value()) << "setModifiers failed";
    return widget;
}

/// Lays out `root` at 200 x 100 and returns its painting.
DrawList paintAt200x100(Widget& root) {
    const Expected<void> result = layoutRoot(root, dims(200.0F, 100.0F));
    EXPECT_TRUE(result.has_value()) << "layoutRoot failed";
    DrawList list;
    root.paintTree(list);
    return list;
}

TEST(WidgetPaint, AC1_AppendsAClipPerWidget) {
    UiContext ui;
    Probe probe{ui};
    ASSERT_TRUE(layoutRoot(probe, dims(200.0F, 100.0F)).has_value());
    DrawList list = listOf({fill(1.0F, 2.0F, 3.0F, 4.0F, kRed)});
    probe.paintTree(list);
    EXPECT_EQ(list, listOf({fill(1.0F, 2.0F, 3.0F, 4.0F, kRed), push(0.0F, 0.0F, 200.0F, 100.0F),
                            pop()}));
}

TEST(WidgetPaint, AC2_PaintsInRootCoordinates) {
    UiContext ui;
    Swatch swatch{ui, kRed};
    static_cast<void>(modified(swatch, ModifierChain{}.then(padding(10.0F))));
    EXPECT_EQ(paintAt200x100(swatch), listOf({push(0.0F, 0.0F, 200.0F, 100.0F),
                                              fill(10.0F, 10.0F, 180.0F, 80.0F, kRed), pop()}));
}

TEST(WidgetPaint, AC3_ChildrenPaintOnTopInOrder) {
    UiContext ui;
    Swatch root{ui, kRed};
    static_cast<void>(modified(root, ModifierChain{}.then(padding(10.0F))));
    static_cast<void>(root.addChild(std::make_unique<Swatch>(ui, kGreen)));
    Swatch& b =
        modified(root.addChild(std::make_unique<Swatch>(ui, kBlue)),
                 ModifierChain{}.then(center()).then(coil::layout::size(dims(40.0F, 20.0F))));
    static_cast<void>(b.addChild(std::make_unique<Probe>(ui)));
    EXPECT_EQ(paintAt200x100(root), listOf({
                                        push(0.0F, 0.0F, 200.0F, 100.0F),
                                        fill(10.0F, 10.0F, 180.0F, 80.0F, kRed),
                                        push(10.0F, 10.0F, 180.0F, 80.0F),
                                        fill(10.0F, 10.0F, 180.0F, 80.0F, kGreen),
                                        pop(),
                                        push(10.0F, 10.0F, 180.0F, 80.0F),
                                        fill(80.0F, 40.0F, 40.0F, 20.0F, kBlue),
                                        push(80.0F, 40.0F, 40.0F, 20.0F),
                                        pop(),
                                        pop(),
                                        pop(),
                                    }));
}

TEST(WidgetPaint, AC4_OpenClipsAreClosed) {
    UiContext ui;
    Probe root{ui};
    static_cast<void>(root.addChild(std::make_unique<Leaky>(ui)));
    static_cast<void>(root.addChild(std::make_unique<Probe>(ui)));
    EXPECT_EQ(paintAt200x100(root), listOf({
                                        push(0.0F, 0.0F, 200.0F, 100.0F),
                                        push(0.0F, 0.0F, 200.0F, 100.0F),
                                        push(5.0F, 5.0F, 10.0F, 10.0F),
                                        pop(),
                                        pop(),
                                        push(0.0F, 0.0F, 200.0F, 100.0F),
                                        pop(),
                                        pop(),
                                    }));
}

TEST(WidgetPaint, AC5_ExtraPopsAreIgnored) {
    UiContext ui;
    Probe root{ui};
    Popper& popper = root.addChild(std::make_unique<Popper>(ui));
    static_cast<void>(popper.addChild(std::make_unique<Probe>(ui)));
    EXPECT_EQ(paintAt200x100(root), listOf({
                                        push(0.0F, 0.0F, 200.0F, 100.0F),
                                        push(0.0F, 0.0F, 200.0F, 100.0F),
                                        push(0.0F, 0.0F, 200.0F, 100.0F),
                                        pop(),
                                        pop(),
                                        pop(),
                                    }));
}

/// Places each child where `places` says.
class Scatter final : public Widget {
public:
    Scatter(UiContext& ui, std::vector<Rect> where)
        : Widget(ui)
        , m_places{std::move(where)} {}

protected:
    void arrangeContent(Rect /*contentBounds*/) override {
        for (std::size_t index = 0; index < childCount(); ++index) {
            childAt(index).arrange(m_places.at(index));
        }
    }

private:
    std::vector<Rect> m_places;
};

TEST(WidgetPaint, WhatLiesOutsideTheClipsAroundItIsLeftOut) {
    UiContext ui;
    Scatter root{ui,
                 {rect(0.0F, 150.0F, 200.0F, 50.0F), rect(190.0F, 10.0F, 50.0F, 50.0F),
                  rect(-80.0F, 0.0F, 40.0F, 40.0F)}};
    static_cast<void>(root.addChild(std::make_unique<Swatch>(ui, kRed)));
    // Partly in view; of its own children, the first is inside it but outside the root.
    Scatter& edge = root.addChild(std::make_unique<Scatter>(
        ui, std::vector{rect(210.0F, 10.0F, 20.0F, 50.0F), rect(190.0F, 20.0F, 20.0F, 5.0F)}));
    static_cast<void>(edge.addChild(std::make_unique<Swatch>(ui, kGreen)));
    static_cast<void>(edge.addChild(std::make_unique<Swatch>(ui, kBlue)));
    static_cast<void>(root.addChild(std::make_unique<Swatch>(ui, kRed)));
    EXPECT_EQ(paintAt200x100(root), listOf({
                                        push(0.0F, 0.0F, 200.0F, 100.0F),
                                        push(190.0F, 10.0F, 50.0F, 50.0F),
                                        push(190.0F, 20.0F, 20.0F, 5.0F),
                                        fill(190.0F, 20.0F, 20.0F, 5.0F, kBlue),
                                        pop(),
                                        pop(),
                                        pop(),
                                    }));
}

TEST(WidgetPaint, OpacityFadesAWidgetWithEverythingInIt) {
    UiContext ui;
    Swatch root{ui, kRed};
    Swatch& outer = root.addChild(std::make_unique<Swatch>(ui, kGreen));
    Swatch& inner = outer.addChild(std::make_unique<Swatch>(ui, kBlue));
    outer.setOpacity(0.5F);
    inner.setOpacity(0.5F);
    const auto all = [](Color color, float alpha) {
        color.a = alpha;
        return fill(0.0F, 0.0F, 200.0F, 100.0F, color);
    };
    const DrawCommand clip = push(0.0F, 0.0F, 200.0F, 100.0F);
    EXPECT_EQ(paintAt200x100(root), listOf({clip, all(kRed, 1.0F), clip, all(kGreen, 0.5F), clip,
                                            all(kBlue, 0.25F), pop(), pop(), pop()}));
    outer.setOpacity(0.0F);
    EXPECT_EQ(paintAt200x100(root), listOf({clip, all(kRed, 1.0F), pop()}));
    EXPECT_EQ(root.findWidgetAt({.x = 5.0F, .y = 5.0F}), &inner);
}

TEST(WidgetPaintDeathTest, AC6_OffThreadPaintDies) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_DEATH(
        {
            UiContext ui;
            Probe probe{ui};
            const bool laidOut = layoutRoot(probe, dims(200.0F, 100.0F)).has_value();
            DrawList list;
            std::thread other{[&] {
                if (laidOut) {
                    probe.paintTree(list);
                }
            }};
            other.join();
        },
        "precondition failed");
}

} // namespace
