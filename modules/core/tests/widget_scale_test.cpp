// Widgets drawn larger or smaller than they are: painting, hit testing and events agree.
#include <coil/core/automation.hpp>
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/painter.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace {

using coil::core::DragEvent;
using coil::core::DragPayload;
using coil::core::IntentRouter;
using coil::core::PointerDown;
using coil::core::PointerEnter;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::Reply;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::platform::PointerButton;

constexpr coil::render::Color kRed{.r = 1.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};

Rect rect(float x, float y, float width, float height) {
    return {.origin = {.x = x, .y = y}, .size = {.width = width, .height = height}};
}

/// What a box was told, and how it answers.
struct Notes {
    std::vector<Point> seen;
    Point lastTip{.x = -1.0F, .y = -1.0F};
    bool isSource = false;
};

/// Puts its child at `place`, remembers the positions it is given, and can be dragged.
class Box final : public Widget {
public:
    Box(UiContext& context, Rect place)
        : Widget(context)
        , m_place{place} {}

    [[nodiscard]] Reply onIntent(const coil::core::RoutedIntent& event) override {
        const auto& intent = event.intent();
        if (const auto* const enter = std::get_if<PointerEnter>(&intent)) {
            m_notes.seen.push_back(enter->position);
        } else if (const auto* const up = std::get_if<PointerUp>(&intent)) {
            m_notes.seen.push_back(up->position);
        }
        return Reply::unhandled();
    }

    [[nodiscard]] std::string tooltip(Point position) const override {
        return position == m_notes.lastTip ? "here" : "";
    }

    [[nodiscard]] std::optional<coil::platform::CursorShape> cursor(Point position) const override {
        return position == m_notes.lastTip ? std::optional{coil::platform::CursorShape::IBeam}
                                           : std::nullopt;
    }

    [[nodiscard]] std::optional<DragPayload> startDrag(Point position) override {
        m_notes.seen.push_back(position);
        return m_notes.isSource ? std::optional{DragPayload{"it", 1}} : std::nullopt;
    }

    [[nodiscard]] bool dragOver(const DragEvent& event) override {
        m_notes.seen.push_back(event.position);
        return true;
    }

    void takeDrop(const DragEvent& event) override { m_notes.seen.push_back(event.position); }

    [[nodiscard]] Notes& notes() noexcept { return m_notes; }

protected:
    void arrangeContent(Rect /*contentBounds*/) override {
        if (childCount() > 0) {
            childAt(0).arrange(m_place);
        }
    }

    void paint(coil::render::Painter& painter) const override { painter.fillRect(bounds(), kRed); }

private:
    Rect m_place;
    Notes m_notes;
};

/// In a window of 200 x 100: `outer` at (10, 10) twice as large, and in it, at (20, 15) of its own
/// coordinates and thus at (30, 20) of the window, `inner` of 20 x 10, half as large: so it shows
/// as it is.
struct Nested {
    Nested() {
        outer = &root.addChild(std::make_unique<Box>(context, rect(20.0F, 15.0F, 20.0F, 10.0F)));
        inner = &outer->addChild(std::make_unique<Box>(context, Rect{}));
        outer->setRenderScale(2.0F);
        inner->setRenderScale(0.5F);
        EXPECT_TRUE(coil::layout::layoutRoot(root, {.width = 200.0F, .height = 100.0F}));
    }

    UiContext context;
    Box root{context, rect(10.0F, 10.0F, 60.0F, 30.0F)};
    Box* outer = nullptr;
    Box* inner = nullptr;
    IntentRouter router{context, root.handle()};
};

TEST(WidgetScale, WhatIsInsideIsDrawnAtItsSizeFromTheCorner) {
    const Nested n;
    coil::render::DrawList list;
    n.root.paintTree(list);
    std::vector<Rect> fills;
    for (const auto& command : list.commands()) {
        if (const auto* const fill = std::get_if<coil::render::FillRect>(&command)) {
            fills.push_back(fill->rect);
        }
    }
    EXPECT_EQ(fills,
              (std::vector{rect(0.0F, 0.0F, 200.0F, 100.0F), rect(10.0F, 10.0F, 120.0F, 60.0F),
                           rect(30.0F, 20.0F, 20.0F, 10.0F)}));
}

TEST(WidgetScale, OnlyWhatShowsAfterScalingIsPainted) {
    const Nested n;
    n.outer->setRenderScale(20.0F); // The inner box now starts at 210.
    coil::render::DrawList list;
    n.root.paintTree(list);
    EXPECT_EQ(list.commands().size(), 6U) << "the root and the outer one, each within a clip";
}

TEST(WidgetScale, PointsAreHitWhereTheyShow) {
    Nested n;
    EXPECT_EQ(n.root.findWidgetAt({.x = 129.0F, .y = 69.0F}), n.outer);
    EXPECT_EQ(n.root.findWidgetAt({.x = 131.0F, .y = 69.0F}), &n.root);
    EXPECT_EQ(n.root.findWidgetAt({.x = 31.0F, .y = 21.0F}), n.inner);
    EXPECT_EQ(n.root.findWidgetAt({.x = 51.0F, .y = 21.0F}), n.outer);
}

TEST(WidgetScale, CoordinatesGoToTheWindowAndBack) {
    const Nested n;
    EXPECT_EQ(n.inner->toRoot(n.inner->bounds()), rect(30.0F, 20.0F, 20.0F, 10.0F));
    EXPECT_EQ(n.outer->toRoot(Point{.x = 20.0F, .y = 15.0F}), (Point{.x = 30.0F, .y = 20.0F}));
    EXPECT_EQ(n.inner->fromRoot(rect(30.0F, 20.0F, 20.0F, 10.0F)), n.inner->bounds());
    EXPECT_EQ(n.root.toRoot(Point{.x = 0.3F, .y = 0.7F}), (Point{.x = 0.3F, .y = 0.7F}));
    const auto snapshot = n.root.automationSnapshot();
    EXPECT_EQ(snapshot.children.at(0).bounds, rect(10.0F, 10.0F, 120.0F, 60.0F));
}

TEST(WidgetScale, EachWidgetGetsPositionsInItsOwnCoordinates) {
    Nested n;
    const Point at{.x = 34.0F, .y = 24.0F};
    const Point inOuter{.x = 22.0F, .y = 17.0F};
    const Point inInner{.x = 24.0F, .y = 19.0F};
    n.outer->notes().lastTip = inOuter;
    static_cast<void>(n.router.route(PointerMove{.position = at}));
    static_cast<void>(n.router.route(PointerUp{.button = PointerButton::Primary, .position = at}));
    EXPECT_EQ(n.root.notes().seen, (std::vector{at, at}));
    EXPECT_EQ(n.outer->notes().seen, (std::vector{inOuter, inOuter}));
    EXPECT_EQ(n.inner->notes().seen, (std::vector{inInner, inInner}));
    EXPECT_EQ(n.router.cursor(), coil::platform::CursorShape::IBeam);
    const auto tip = n.router.tooltip();
    EXPECT_EQ(tip ? tip->position : Point{}, at) << "in the window";
    EXPECT_EQ(tip ? tip->widget : coil::core::WidgetHandle{}, n.outer->handle());
}

TEST(WidgetScale, SoDoDrags) {
    Nested n;
    n.outer->notes().isSource = true;
    static_cast<void>(n.router.route(
        PointerDown{.button = PointerButton::Primary, .position = {.x = 110.0F, .y = 60.0F}}));
    n.outer->notes().seen.clear();
    static_cast<void>(n.router.route(PointerMove{.position = {.x = 100.0F, .y = 60.0F}}));
    static_cast<void>(n.router.route(
        PointerUp{.button = PointerButton::Primary, .position = {.x = 90.0F, .y = 60.0F}}));
    const Point start{.x = 60.0F, .y = 35.0F};
    const Point over{.x = 55.0F, .y = 35.0F};
    const Point drop{.x = 50.0F, .y = 35.0F};
    EXPECT_EQ(n.outer->notes().seen, (std::vector{start, over, drop, drop}));
}

} // namespace
