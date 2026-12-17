// Drag and drop: a payload from one widget to another, run by the router.
#include <coil/core/drag.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/core/widget_handle.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::DragEvent;
using coil::core::DragPayload;
using coil::core::IntentRouter;
using coil::core::Reply;
using coil::core::RoutedIntent;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::platform::CursorShape;

using Log = std::vector<std::string>;

/// Logs what it hears of drags. It may offer a number to drag, and takes numbers up to `limit`.
class Box final : public Widget {
public:
    Box(UiContext& context, std::string name, Log& log)
        : Widget(context)
        , m_name{std::move(name)}
        , m_log{&log} {}

    void offer(std::optional<int> number) { m_offers = number; }

    void setLimit(int limit) { m_limit = limit; }

    void setCaptures(bool captures) { m_captures = captures; }

    [[nodiscard]] Reply onIntent(const RoutedIntent& event) override {
        if (std::holds_alternative<coil::core::PointerDown>(event.intent())) {
            return m_captures ? Reply::handled().capturePointer() : Reply::unhandled();
        }
        if (std::holds_alternative<coil::core::PointerUp>(event.intent())) {
            add("up");
        }
        return Reply::unhandled();
    }

    [[nodiscard]] std::optional<DragPayload> startDrag(Point position) override {
        add("start at " + std::to_string(static_cast<int>(position.x)));
        return m_offers ? std::optional{DragPayload{std::to_string(*m_offers), *m_offers}}
                        : std::nullopt;
    }

    void dragEnded(bool dropped) override { add(dropped ? "ended" : "given up"); }

    [[nodiscard]] bool dragOver(const DragEvent& event) override {
        const int* const number = event.payload.get<int>();
        return number != nullptr && m_limit && *number <= *m_limit;
    }

    void dragLeft() override { add("left"); }

    void takeDrop(const DragEvent& event) override { add("took " + event.payload.label()); }

private:
    void add(const std::string& what) { m_log->push_back(m_name + " " + what); }

    std::string m_name;
    Log* m_log;
    std::optional<int> m_offers;
    std::optional<int> m_limit;
    bool m_captures = false;
};

/// Places its children side by side, 100 wide each.
class Row final : public Widget {
public:
    explicit Row(UiContext& context)
        : Widget(context) {}

protected:
    void arrangeContent(Rect area) override {
        for (std::size_t i = 0; i < childCount(); ++i) {
            childAt(i).arrange({.origin = {.x = static_cast<float>(i) * 100.0F, .y = 0.0F},
                                .size = {.width = 100.0F, .height = area.size.height}});
        }
    }
};

/// A source at 0, a target for small numbers at 100 and one for larger ones at 200, with a child
/// that takes nothing.
struct Harness {
    UiContext context;
    Log log;
    Row root{context};
    Box* source = add(root, "source");
    Box* small = add(root, "small");
    Box* large = add(root, "large");
    Box* inner = add(*large, "inner");
    IntentRouter router{context, root.handle()};

    Harness() {
        source->offer(5);
        small->setLimit(3);
        large->setLimit(9);
        EXPECT_TRUE(coil::layout::layoutRoot(root, {.width = 300.0F, .height = 50.0F}).has_value());
    }

    Box* add(Widget& parent, const std::string& name) {
        return &parent.addChild(std::make_unique<Box>(context, name, log));
    }

    void press(float x) {
        static_cast<void>(router.route(coil::core::PointerDown{
            .window = {}, .pointer = {}, .position = {.x = x, .y = 10.0F}}));
    }

    void move(float x) {
        static_cast<void>(router.route(coil::core::PointerMove{
            .window = {}, .pointer = {}, .position = {.x = x, .y = 10.0F}}));
    }

    void release(float x) {
        static_cast<void>(router.route(
            coil::core::PointerUp{.window = {}, .pointer = {}, .position = {.x = x, .y = 10.0F}}));
    }

    /// The target of the drag, or the null handle.
    [[nodiscard]] coil::core::WidgetHandle target() const {
        return router.drag() ? router.drag()->target : coil::core::WidgetHandle{};
    }
};

TEST(Drag, APayloadIsTakenWhereItIsDropped) {
    Harness h;
    h.press(50);
    h.move(53);
    EXPECT_FALSE(h.router.drag().has_value()) << "too close to the press";
    h.move(60);
    EXPECT_TRUE(h.router.drag().has_value());
    EXPECT_EQ(h.target(), coil::core::WidgetHandle{});
    EXPECT_EQ(h.router.cursor(), CursorShape::Arrow);
    h.move(250);
    EXPECT_EQ(h.target(), h.large->handle()) << "its child does not want it";
    EXPECT_EQ(h.router.cursor(), CursorShape::Move);
    h.release(260);
    EXPECT_FALSE(h.router.drag().has_value());
    EXPECT_EQ(h.log, (Log{"source start at 50", "large took 5", "source ended"}))
        << "and no widget heard of the release";
}

TEST(Drag, AWidgetThatRefusesThePayloadIsNoTarget) {
    Harness h;
    h.press(50);
    h.move(150);
    EXPECT_EQ(h.target(), coil::core::WidgetHandle{});
    h.move(250);
    h.move(150);
    h.release(150);
    EXPECT_EQ(h.log, (Log{"source start at 50", "large left", "source given up"}));
}

TEST(Drag, CancelGivesItUpAndTheReleaseThatFollowsIsAnOrdinaryOne) {
    Harness h;
    h.press(50);
    h.move(250);
    EXPECT_TRUE(h.router.route(coil::core::Cancel{}).isHandled());
    EXPECT_FALSE(h.router.drag().has_value());
    h.release(250);
    EXPECT_EQ(h.log,
              (Log{"source start at 50", "large left", "source given up", "inner up", "large up"}));
}

TEST(Drag, OnlyAPrimaryPressThatNothingCapturesDrags) {
    Harness h;
    h.source->setCaptures(true);
    h.press(50);
    h.move(80);
    EXPECT_FALSE(h.router.drag().has_value());
    h.release(80);
    h.source->setCaptures(false);
    static_cast<void>(
        h.router.route(coil::core::PointerDown{.window = {},
                                               .pointer = {},
                                               .button = coil::platform::PointerButton::Secondary,
                                               .position = {.x = 50.0F, .y = 10.0F}}));
    h.move(80);
    h.release(80);
    h.move(99);
    EXPECT_FALSE(h.router.drag().has_value()) << "nothing is pressed";
    EXPECT_EQ(h.log, (Log{"source up", "source up"}));
}

TEST(Drag, WithNothingToDragThePointerGoesOnAsUsual) {
    Harness h;
    h.source->offer(std::nullopt);
    h.press(50);
    h.move(60);
    h.move(90);
    h.release(90);
    EXPECT_EQ(h.log, (Log{"source start at 50", "source up"})) << "asked once";
}

TEST(Drag, ItsWidgetsMayGoAwayMeanwhile) {
    Harness h;
    h.press(50);
    h.move(250);
    h.root.removeChild(*h.source);
    h.root.removeChild(*h.large);
    h.release(250);
    EXPECT_FALSE(h.router.drag().has_value());
    EXPECT_EQ(h.log, (Log{"source start at 50"}));
}

TEST(Drag, ADisabledWidgetTakesNothing) {
    Harness h;
    h.large->setEnabled(false);
    h.press(50);
    h.move(250);
    EXPECT_EQ(h.target(), coil::core::WidgetHandle{});
    h.router.cancelDrag();
    EXPECT_EQ(h.log, (Log{"source start at 50", "source given up"}));
}

TEST(DragPayload, GivesItsValueOnlyAsTheTypeItHasAndSharesItWithCopies) {
    const DragPayload payload{"three", std::vector<int>{1, 2, 3}};
    const std::vector<DragPayload> copies(2, payload);
    EXPECT_EQ(payload.get<int>(), nullptr);
    ASSERT_NE(payload.get<std::vector<int>>(), nullptr);
    EXPECT_EQ(copies.back().get<std::vector<int>>(), payload.get<std::vector<int>>());
}

} // namespace
