// GraphCanvas: the gestures that edit a graph, in the order an application hears of them, and the
// view of it.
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
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/graph_canvas.hpp>
#include <coil/widgets/text_cache.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::platform::PointerButton;
using coil::platform::WindowId;
using coil::widgets::Graph;
using coil::widgets::GraphCanvas;
using coil::widgets::GraphCanvasStyle;
using coil::widgets::GraphEdit;
using coil::widgets::GraphLink;
using coil::widgets::GraphMove;
using coil::widgets::GraphNode;
using coil::widgets::GraphNodeId;
using coil::widgets::GraphPort;

constexpr WindowId kWindow{.value = 1};
constexpr coil::platform::PointerId kMouse{.value = 1};

[[nodiscard]] GraphPort inlet(GraphNodeId node, std::size_t index = 0) {
    return {.node = node, .index = index, .isOutlet = false};
}

[[nodiscard]] GraphPort outlet(GraphNodeId node, std::size_t index = 0) {
    return {.node = node, .index = index, .isOutlet = true};
}

[[nodiscard]] std::string nameOf(GraphPort port) {
    return std::format("{}{}{}", port.isOutlet ? "out" : "in", port.node, port.index);
}

/// An application's editor: keeps the graph, and writes down what it hears.
class Editor final : public GraphCanvas {
public:
    Editor(coil::core::UiContext& context, const coil::render::TextShaper& shaper)
        : GraphCanvas(context, shaper, GraphCanvasStyle{}) {}

    using Press = BodyPress;

    /// 100 x 100 nodes, with two inlets, an outlet and a body 22 high.
    void add(GraphNodeId id, Point at) {
        model.nodes.push_back(GraphNode{.id = id,
                                        .position = at,
                                        .width = 100.0F,
                                        .title = std::format("Node {}", id),
                                        .inlets = {{.label = "a"}, {.label = "b"}},
                                        .outlets = {{.label = "out"}},
                                        .bodyHeight = 22.0F});
        setGraph(model);
    }

    Graph model;
    std::vector<std::string> heard;
    bool hasMenu = true;
    BodyPress onBody = BodyPress::Ignored;

protected:
    void editBegins() override { heard.emplace_back("begin"); }

    void editEnds(GraphEdit edit) override {
        constexpr std::array kNames{"moved", "connected", "disconnected"};
        heard.emplace_back(kNames.at(static_cast<std::size_t>(edit)));
    }

    void moveNodes(std::span<const GraphMove> moves) override {
        for (const GraphMove& move : moves) {
            std::ranges::find(model.nodes, move.node, &GraphNode::id)->position = move.position;
        }
        setGraph(model);
    }

    void connect(GraphPort from, GraphPort to) override {
        heard.push_back(std::format("{} to {}", nameOf(from), nameOf(to)));
        model.links.push_back({.outlet = from, .inlet = to});
        setGraph(model);
    }

    void disconnect(GraphPort from) override {
        heard.push_back(std::format("off {}", nameOf(from)));
        std::erase_if(model.links, [from](const GraphLink& link) { return link.inlet == from; });
        setGraph(model);
    }

    void selectionChanged() override { heard.emplace_back("selection"); }

    [[nodiscard]] bool openMenu(WindowId /*window*/, Point /*at*/,
                                std::optional<GraphNodeId> node) override {
        heard.push_back(node ? std::format("menu {}", *node) : "menu");
        return hasMenu;
    }

    void wireDropped(WindowId /*window*/, Point /*at*/, GraphPort port) override {
        heard.push_back(std::format("dropped {}", nameOf(port)));
    }

    [[nodiscard]] BodyPress bodyPressed(GraphNodeId id, Point /*at*/) override {
        heard.push_back(std::format("body {}", id));
        return onBody;
    }

    void bodyDragged(GraphNodeId id, Point /*at*/) override {
        heard.push_back(std::format("drag {}", id));
    }

    void bodyReleased(GraphNodeId id) override { heard.push_back(std::format("release {}", id)); }

    void paintBody(coil::render::Painter& /*painter*/, GraphNodeId id,
                   Rect /*body*/) const override {
        painted.push_back(id);
    }

public:
    mutable std::vector<GraphNodeId> painted; ///< The bodies, since it was last cleared.
};

class Box final : public coil::core::Widget {
public:
    explicit Box(coil::core::UiContext& ui)
        : Widget(ui) {}
};

/// A 600 x 400 canvas at (0, 0).
struct Harness {
    Harness() {
        EXPECT_TRUE(coil::layout::layoutRoot(root, Size{.width = 600.0F, .height = 400.0F}));
    }

    void press(Point at, PointerButton button = PointerButton::Primary, bool shift = false) {
        static_cast<void>(router.route(coil::core::PointerDown{.window = kWindow,
                                                               .pointer = kMouse,
                                                               .button = button,
                                                               .position = at,
                                                               .modifiers = {.shift = shift}}));
    }

    void move(Point at) {
        static_cast<void>(router.route(
            coil::core::PointerMove{.window = kWindow, .pointer = kMouse, .position = at}));
    }

    void release(Point at, PointerButton button = PointerButton::Primary) {
        static_cast<void>(router.route(coil::core::PointerUp{
            .window = kWindow, .pointer = kMouse, .button = button, .position = at}));
    }

    void drag(Point from, Point to, PointerButton button = PointerButton::Primary) {
        press(from, button);
        move(to);
        release(to, button);
    }

    [[nodiscard]] bool menu(Point at) {
        return router.route(coil::core::OpenContextMenu{.window = kWindow, .position = at})
            .isHandled();
    }

    [[nodiscard]] Point port(GraphPort of) const {
        const std::optional<Point> at = canvas->portPoint(of);
        EXPECT_TRUE(at.has_value());
        return at.value_or(Point{});
    }

    [[nodiscard]] Point title(GraphNodeId id) const {
        const Rect node = canvas->nodeBounds(id).value_or(Rect{});
        return {.x = node.left() + 50.0F, .y = node.top() + 10.0F};
    }

    [[nodiscard]] Point body(GraphNodeId id) const {
        const Rect area = canvas->bodyBounds(id).value_or(Rect{});
        return {.x = area.left() + 50.0F, .y = area.top() + 10.0F};
    }

    [[nodiscard]] std::vector<std::string> takeHeard() const {
        return std::exchange(canvas->heard, {});
    }

    /// How many meshes, i.e. wires, are drawn.
    [[nodiscard]] std::size_t wires() const {
        coil::render::DrawList list;
        root.paintTree(list);
        return static_cast<std::size_t>(
            std::ranges::count_if(list.commands(), [](const auto& command) {
                return std::holds_alternative<coil::render::FillMesh>(command);
            }));
    }

    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    Box root{context};
    Editor* canvas = &root.addChild(std::make_unique<Editor>(context, engine));
    coil::core::IntentRouter router{context, root.handle()};
};

using Lines = std::vector<std::string>;

TEST(WireCurve, LeavesItsOutletRightAndEntersItsInletFromTheLeft) {
    const Point from{.x = 100, .y = 50};
    const Point to{.x = 300, .y = 150};
    EXPECT_EQ(
        coil::widgets::wireCurve(from, to),
        (std::array<Point, 4>{from, Point{.x = 200, .y = 50}, Point{.x = 200, .y = 150}, to}));
    const Point behind{.x = 90, .y = 50};
    EXPECT_EQ(
        coil::widgets::wireCurve(from, behind),
        (std::array<Point, 4>{from, Point{.x = 140, .y = 50}, Point{.x = 50, .y = 50}, behind}))
        << "at least 40 out, also to an inlet on the left";
}

TEST(GraphCanvas, ADragFromEitherPortConnectsTheTwoBetweenBeginAndEnd) {
    Harness h;
    h.canvas->add(1, {.x = 20, .y = 20});
    h.canvas->add(2, {.x = 300, .y = 20});
    h.press(h.port(outlet(1)));
    h.move({.x = 200, .y = 200});
    EXPECT_TRUE(h.canvas->isWiring());
    EXPECT_EQ(h.wires(), 1U) << "the wire being dragged";
    h.move(h.port(inlet(2, 1)));
    h.release(h.port(inlet(2, 1)));
    EXPECT_EQ(h.takeHeard(), (Lines{"begin", "out10 to in21", "connected"}));
    EXPECT_FALSE(h.canvas->isWiring());
    h.drag(h.port(inlet(1)), h.port(outlet(2)));
    EXPECT_EQ(h.takeHeard(), (Lines{"begin", "out20 to in10", "connected"}));
    EXPECT_EQ(h.wires(), 2U);
}

TEST(GraphCanvas, OnlyPortsOfTheOtherSideOfAnotherNodeTakeAWire) {
    Harness h;
    h.canvas->add(1, {.x = 20, .y = 20});
    h.canvas->add(2, {.x = 300, .y = 20});
    h.drag(h.port(outlet(1)), h.port(outlet(2)));
    h.drag(h.port(outlet(1)), h.port(inlet(1)));
    EXPECT_EQ(h.takeHeard(), (Lines{"begin", "disconnected", "begin", "disconnected"}));
    h.drag(h.port(outlet(1)), {.x = 200, .y = 300});
    EXPECT_EQ(h.takeHeard(), (Lines{"begin", "disconnected", "dropped out10"}))
        << "on the empty canvas, the application may offer a node";
}

TEST(GraphCanvas, AConnectedInletGivesUpItsWire) {
    Harness h;
    h.canvas->add(1, {.x = 20, .y = 20});
    h.canvas->add(2, {.x = 300, .y = 20});
    h.drag(h.port(outlet(1)), h.port(inlet(2)));
    static_cast<void>(h.takeHeard());
    h.drag(h.port(inlet(2)), h.port(inlet(2, 1)));
    EXPECT_EQ(h.takeHeard(), (Lines{"begin", "off in20", "out10 to in21", "connected"}));
    h.drag(h.port(inlet(2, 1)), {.x = 200, .y = 300});
    EXPECT_EQ(h.takeHeard(), (Lines{"begin", "off in21", "disconnected"}))
        << "pulled off, not looking for a node";
    EXPECT_EQ(h.wires(), 0U);
}

TEST(GraphCanvas, ADragMovesTheSelectionAndAClickMovesNothing) {
    Harness h;
    h.canvas->add(1, {.x = 20, .y = 20});
    h.canvas->add(2, {.x = 300, .y = 20});
    h.canvas->selectAll();
    static_cast<void>(h.takeHeard());
    h.drag(h.title(1), {.x = h.title(1).x + 30.4F, .y = h.title(1).y + 50.0F});
    EXPECT_EQ(h.canvas->graph().nodes.at(0).position, (Point{.x = 50, .y = 70})) << "whole units";
    EXPECT_EQ(h.canvas->graph().nodes.at(1).position, (Point{.x = 330, .y = 70}));
    h.drag(h.title(1), h.title(1));
    EXPECT_EQ(h.takeHeard(), (Lines{"begin", "moved", "begin", "moved"}));
    EXPECT_EQ(h.canvas->graph().nodes.at(0).position, (Point{.x = 50, .y = 70}));
}

TEST(GraphCanvas, TheSelectionIsToldOnceItIsSettled) {
    Harness h;
    h.canvas->add(1, {.x = 20, .y = 20});
    h.canvas->add(2, {.x = 300, .y = 20});
    h.press({.x = 5, .y = 5});
    h.move({.x = 100, .y = 100});
    EXPECT_EQ(h.canvas->selection(), std::vector<GraphNodeId>{1}) << "live";
    h.move({.x = 400, .y = 100});
    EXPECT_EQ(h.canvas->selection(), (std::vector<GraphNodeId>{1, 2}));
    EXPECT_EQ(h.takeHeard(), Lines{});
    h.release({.x = 400, .y = 100});
    EXPECT_EQ(h.takeHeard(), Lines{"selection"});
}

TEST(GraphCanvas, OnlyWhatExistsIsSelected) {
    const Harness h;
    h.canvas->add(1, {.x = 20, .y = 20});
    h.canvas->add(2, {.x = 300, .y = 20});
    h.canvas->select({2, 2, 7});
    EXPECT_EQ(h.canvas->selection(), std::vector<GraphNodeId>{2}) << "what exists, once";
    std::erase_if(h.canvas->model.nodes, [](const GraphNode& node) { return node.id == 2; });
    h.canvas->setGraph(h.canvas->model);
    EXPECT_TRUE(h.canvas->selection().empty()) << "what is gone is not selected";
    EXPECT_EQ(h.takeHeard(), (Lines{"selection", "selection"}));
}

TEST(GraphCanvas, ABodyTakesItsPressOrLeavesItToTheNode) {
    Harness h;
    h.canvas->add(1, {.x = 20, .y = 20});
    h.canvas->onBody = Editor::Press::Dragged;
    h.drag(h.body(1), {.x = 400, .y = 300});
    EXPECT_EQ(h.takeHeard(), (Lines{"body 1", "drag 1", "drag 1", "release 1"}));
    h.canvas->onBody = Editor::Press::Handled;
    h.drag(h.body(1), {.x = 400, .y = 300});
    EXPECT_EQ(h.takeHeard(), Lines{"body 1"});
    EXPECT_TRUE(h.canvas->selection().empty());
    h.canvas->onBody = Editor::Press::Ignored;
    h.drag(h.body(1), h.body(1));
    EXPECT_EQ(h.takeHeard(), (Lines{"body 1", "selection", "begin", "moved"}));
}

TEST(GraphCanvas, OnlyWhatIsInViewIsDrawn) {
    const Harness h;
    h.canvas->add(1, {.x = 20, .y = 20});
    h.canvas->add(2, {.x = 5000, .y = 20});
    h.canvas->add(3, {.x = 5300, .y = 20});
    h.canvas->model.links = {{.outlet = outlet(2), .inlet = inlet(3)},
                             {.outlet = outlet(9), .inlet = inlet(1)}};
    h.canvas->setGraph(h.canvas->model);
    EXPECT_EQ(h.canvas->graph().links.size(), 1U) << "there is no node 9";
    EXPECT_EQ(h.wires(), 0U);
    EXPECT_EQ(std::exchange(h.canvas->painted, {}), std::vector<GraphNodeId>{1});
    h.canvas->centreOn({.x = 5200, .y = 60});
    EXPECT_EQ(h.wires(), 1U);
    EXPECT_EQ(h.canvas->painted, (std::vector<GraphNodeId>{2, 3}));
    EXPECT_EQ(h.canvas->visibleNodes(), (std::vector<GraphNodeId>{2, 3}));
}

TEST(GraphCanvas, AMenuIsAboutTheSelectionAndGoesOnIfThereIsNone) {
    Harness h;
    h.canvas->add(1, {.x = 20, .y = 20});
    EXPECT_TRUE(h.menu(h.title(1)));
    EXPECT_EQ(h.takeHeard(), (Lines{"selection", "menu 1"}));
    h.canvas->hasMenu = false;
    EXPECT_FALSE(h.menu({.x = 400, .y = 300}));
    // A secondary drag pans, and no menu follows it.
    static_cast<void>(h.takeHeard());
    h.drag({.x = 400, .y = 300}, {.x = 420, .y = 310}, PointerButton::Secondary);
    EXPECT_TRUE(h.menu({.x = 420, .y = 310}));
    EXPECT_EQ(h.takeHeard(), Lines{});
    EXPECT_EQ(h.canvas->scrollOffset(), (Point{.x = -20, .y = -10}));
}

TEST(GraphCanvas, AGhostShowsWithoutBeingThere) {
    const Harness h;
    h.canvas->setGhost(GraphNode{.id = 0, .position = {.x = 50, .y = 50}, .title = "New"});
    coil::render::DrawList list;
    h.root.paintTree(list);
    const GraphCanvasStyle style;
    EXPECT_TRUE(std::ranges::any_of(list.commands(), [&style](const auto& command) {
        const auto* box = std::get_if<coil::render::FillRoundedRect>(&command);
        coil::render::Color faded = style.node;
        faded.a *= 0.45F;
        return box != nullptr && box->paint == coil::render::Paint{faded};
    }));
    EXPECT_EQ(h.canvas->nodeAt({.x = 60, .y = 60}), std::nullopt);
}

TEST(TextCache, FitsATextByReplacingItsEnd) {
    coil::render::testing::FakeTextEngine engine;
    const coil::widgets::TextCache cache{engine, engine.addFont({}), 10.0F};
    const coil::render::MeasuredText* const whole = cache.text("Multiply");
    ASSERT_NE(whole, nullptr);
    EXPECT_EQ(cache.text("Multiply"), whole) << "kept";
    EXPECT_EQ(cache.fitted("Multiply", whole->size.width), whole);
    const coil::render::MeasuredText* const cut =
        cache.fitted("Multiply", whole->size.width * 0.6F);
    ASSERT_NE(cut, nullptr);
    EXPECT_LE(cut->size.width, whole->size.width * 0.6F);
    EXPECT_GT(cut->size.width, whole->size.width * 0.3F);
}

} // namespace
