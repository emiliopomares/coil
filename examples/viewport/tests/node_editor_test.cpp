// NodeCanvas and NodePalette: palette rows dragged onto the canvas add nodes; nodes are dragged
// around; outlets and inlets are wired by dragging between them; a connected inlet gives up its
// wire.
#include "node_canvas.hpp"
#include "node_graph.hpp"
#include "node_palette.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/alignment.hpp>
#include <coil/layout/layout_element.hpp>
#include <coil/layout/modifier.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/draw_list.hpp>
#include <coil/render/mesh.hpp>
#include <coil/render/paint.hpp>
#include <coil/render/path.hpp>
#include <coil/render/tessellate.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/graph_canvas.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using coil::core::IntentRouter;
using coil::core::PointerDown;
using coil::core::PointerMove;
using coil::core::PointerUp;
using coil::core::UiContext;
using coil::core::Widget;
using coil::foundation::Expected;
using coil::foundation::Insets;
using coil::foundation::Point;
using coil::foundation::Rect;
using coil::foundation::Size;
using coil::layout::Alignment;
using coil::layout::ModifierChain;
using coil::platform::PointerButton;
using coil::render::testing::FakeTextEngine;
using viewport_demo::Link;
using viewport_demo::NodeCanvas;
using viewport_demo::NodeId;
using viewport_demo::NodeKind;
using viewport_demo::NodePalette;

constexpr coil::platform::WindowId kWindow{.value = 1};
constexpr coil::platform::PointerId kMouse{.value = 1};
constexpr float kPaletteWidth = 160.0F;
constexpr float kWireWidth = 3.0F;

class Box final : public Widget {
public:
    explicit Box(UiContext& ui)
        : Widget(ui) {}
};

Point centre(Rect rect) {
    return Point{.x = rect.left() + (rect.size.width / 2.0F),
                 .y = rect.top() + (rect.size.height / 2.0F)};
}

/// A 600 x 400 window: the canvas on the left, the palette (kPaletteWidth wide) on the right.
struct Harness {
    Harness() {
        auto madeCanvas = std::make_unique<NodeCanvas>(
            context, engine, font, 10.0F,
            [this](const std::string& line) { lines.push_back(line); });
        EXPECT_TRUE(madeCanvas->setModifiers(
            ModifierChain{}.then(coil::layout::padding(Insets{.right = kPaletteWidth}))));
        canvas = &root.addChild(std::move(madeCanvas));
        Expected<std::unique_ptr<NodePalette>> madePalette =
            NodePalette::create(context, engine, font, 10.0F, *canvas);
        EXPECT_TRUE(madePalette.has_value());
        if (!madePalette) {
            return;
        }
        EXPECT_TRUE((*madePalette)
                        ->setModifiers(ModifierChain{}
                                           .then(coil::layout::padding(Insets{.left = 440.0F}))
                                           .then(coil::layout::align(Alignment::topStart()))));
        palette = &root.addChild(std::move(*madePalette));
        relayout();
    }

    void relayout() {
        EXPECT_TRUE(coil::layout::layoutRoot(root, Size{.width = 600, .height = 400}));
    }

    void press(Point at) {
        static_cast<void>(router.route(PointerDown{.window = kWindow,
                                                   .pointer = kMouse,
                                                   .button = PointerButton::Primary,
                                                   .position = at}));
    }

    void move(Point at) {
        static_cast<void>(
            router.route(PointerMove{.window = kWindow, .pointer = kMouse, .position = at}));
    }

    void release(Point at) {
        static_cast<void>(router.route(PointerUp{.window = kWindow,
                                                 .pointer = kMouse,
                                                 .button = PointerButton::Primary,
                                                 .position = at}));
    }

    void press(Point at, PointerButton button, bool shift = false) {
        static_cast<void>(router.route(PointerDown{.window = kWindow,
                                                   .pointer = kMouse,
                                                   .button = button,
                                                   .position = at,
                                                   .modifiers = {.shift = shift}}));
    }

    void release(Point at, PointerButton button) {
        static_cast<void>(router.route(
            PointerUp{.window = kWindow, .pointer = kMouse, .button = button, .position = at}));
    }

    /// A drag with `button` (and Shift if `shift`), as drag() does.
    void drag(Point from, Point to, PointerButton button, bool shift = false) {
        press(from, button, shift);
        move(Point{.x = (from.x + to.x) / 2.0F, .y = (from.y + to.y) / 2.0F});
        move(to);
        release(to, button);
    }

    void click(Point at, bool shift = false) {
        press(at, PointerButton::Primary, shift);
        release(at, PointerButton::Primary);
    }

    void wheel(Point at, float deltaX, float deltaY) {
        static_cast<void>(router.route(coil::core::Scroll{
            .window = kWindow, .position = at, .deltaX = deltaX, .deltaY = deltaY}));
    }

    /// What the mapper sends for a secondary release: the release, then the menu request.
    void secondaryRelease(Point at) {
        release(at, PointerButton::Secondary);
        static_cast<void>(
            router.route(coil::core::OpenContextMenu{.window = kWindow, .position = at}));
    }

    /// Presses at `from`, moves halfway and to `to`, and releases there.
    void drag(Point from, Point to) {
        press(from);
        move(Point{.x = (from.x + to.x) / 2.0F, .y = (from.y + to.y) / 2.0F});
        move(to);
        release(to);
    }

    /// Drags palette row `kind` to `at`; the id of the node it added (0, and a failure, if none).
    NodeId dropNode(NodeKind kind, Point at) {
        const std::size_t before = canvas->nodes().nodes().size();
        drag(centre(palette->rowBounds(static_cast<std::size_t>(kind))), at);
        if (canvas->nodes().nodes().size() != before + 1) {
            ADD_FAILURE() << "no node added";
            return 0;
        }
        return canvas->nodes().nodes().back().id;
    }

    [[nodiscard]] Rect nodeBounds(NodeId id) const {
        const std::optional<Rect> found = canvas->nodeBounds(id);
        EXPECT_TRUE(found.has_value());
        return found.value_or(Rect{});
    }

    [[nodiscard]] Point portAt(coil::widgets::GraphPort port) const {
        const std::optional<Point> found = canvas->portPoint(port);
        EXPECT_TRUE(found.has_value());
        return found.value_or(Point{});
    }

    [[nodiscard]] Point inletAt(NodeId id, std::size_t index) const {
        return portAt({.node = id, .index = index, .isOutlet = false});
    }

    [[nodiscard]] Point outletAt(NodeId id, std::size_t index) const {
        return portAt({.node = id, .index = index, .isOutlet = true});
    }

    /// Where the node that a drop would add is shown, if it is.
    [[nodiscard]] std::optional<Rect> previewBounds() const {
        const std::optional<coil::widgets::GraphNode>& ghost = canvas->ghost();
        if (!ghost) {
            return std::nullopt;
        }
        return canvas->view().toWindow(
            Rect{.origin = ghost->position, .size = canvas->nodeSize(*ghost)});
    }

    UiContext context;
    FakeTextEngine engine;
    coil::render::FontId font = engine.addFont({});
    Box root{context};
    NodeCanvas* canvas = nullptr;
    NodePalette* palette = nullptr;
    std::vector<std::string> lines;
    IntentRouter router{context, root.handle()};
};

/// A header point of node `id`.
Point header(const Harness& h, NodeId id) {
    const Rect bounds = h.nodeBounds(id);
    return Point{.x = bounds.left() + 30, .y = bounds.top() + 10};
}

TEST(NodeEditor, ThePaletteSitsBesideTheCanvasWithARowPerKind) {
    const Harness h;
    ASSERT_NE(h.palette, nullptr);
    EXPECT_EQ(h.canvas->contentBounds(),
              (Rect{.origin = {}, .size = {.width = 440, .height = 400}}));
    // Heading "Nodes: drag into the editor" (font 10: 10 high) at padding 10, then a gap of 8.
    EXPECT_EQ(h.palette->rowBounds(0),
              (Rect{.origin = {.x = 450, .y = 28}, .size = {.width = 135, .height = 30}}));
    EXPECT_EQ(h.palette->rowBounds(2).top(), 28.0F + (2 * 36.0F));
}

TEST(NodeEditor, DraggingARowOntoTheCanvasAddsANodeCentredThere) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId add = h.dropNode(NodeKind::Add, {.x = 200, .y = 150});
    ASSERT_EQ(h.canvas->nodes().nodes().size(), 1U);
    const viewport_demo::Node& node = *h.canvas->nodes().find(add);
    EXPECT_EQ(node.kind, NodeKind::Add);
    EXPECT_EQ(centre(h.nodeBounds(add)), (Point{.x = 200, .y = 150}));
    EXPECT_EQ(h.lines, std::vector<std::string>{"node added: Add #1 at (125, 109)"});
    EXPECT_FALSE(h.previewBounds().has_value());
    EXPECT_FALSE(h.palette->dragging().has_value());
}

TEST(NodeEditor, ADragShowsAPreviewOnlyOverTheCanvas) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const Point row = centre(h.palette->rowBounds(0));
    h.press(row);
    h.move({.x = row.x + 2, .y = row.y}); // under the threshold: not a drag yet
    EXPECT_FALSE(h.palette->dragging().has_value());
    h.move({.x = 100, .y = 100});
    EXPECT_EQ(h.palette->dragging(), NodeKind::Source);
    ASSERT_TRUE(h.previewBounds().has_value());
    EXPECT_EQ(centre(h.previewBounds().value_or(Rect{})), (Point{.x = 100, .y = 100}));
    h.move(row); // back over the palette
    EXPECT_FALSE(h.previewBounds().has_value());
    h.release(row);
    EXPECT_TRUE(h.canvas->nodes().nodes().empty());
    EXPECT_TRUE(h.lines.empty());
}

TEST(NodeEditor, AClickOnARowAddsNothing) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const Point row = centre(h.palette->rowBounds(1));
    h.press(row);
    h.release(row);
    EXPECT_TRUE(h.canvas->nodes().nodes().empty());
}

TEST(NodeEditor, DraggingANodeMovesItAndPutsItOnTop) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId first = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    const NodeId second = h.dropNode(NodeKind::Result, {.x = 300, .y = 300});
    ASSERT_EQ(h.canvas->nodes().nodes().size(), 2U);
    const Rect before = h.nodeBounds(first);
    const Point grab{.x = before.left() + 30, .y = before.top() + 10}; // on the header
    h.drag(grab, {.x = grab.x + 50, .y = grab.y + 70});
    EXPECT_EQ(h.nodeBounds(first).origin, (Point{.x = before.left() + 50, .y = before.top() + 70}));
    EXPECT_EQ(h.canvas->nodes().nodes().back().id, first);
    EXPECT_EQ(h.canvas->nodes().nodes().front().id, second);
    EXPECT_EQ(h.lines.back(), "node moved: Source #1 to (75, 141)");
}

TEST(NodeEditor, DraggingFromAnOutletToAnInletConnectsThem) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId source = h.dropNode(NodeKind::Source, {.x = 90, .y = 80});
    const NodeId add = h.dropNode(NodeKind::Add, {.x = 300, .y = 150});
    ASSERT_EQ(h.canvas->nodes().nodes().size(), 2U);
    const Point outlet = h.outletAt(source, 0);
    const Point inlet = h.inletAt(add, 1);
    h.press(outlet);
    h.move({.x = 200, .y = 120});
    EXPECT_TRUE(h.canvas->isWiring());
    h.move({.x = inlet.x + 4, .y = inlet.y - 3}); // within the port's reach
    h.release({.x = inlet.x + 4, .y = inlet.y - 3});
    EXPECT_FALSE(h.canvas->isWiring());
    ASSERT_EQ(h.canvas->nodes().links().size(), 1U);
    EXPECT_EQ(h.canvas->nodes().links().front(),
              (Link{.from = {.node = source}, .to = {.node = add, .port = 1}}));
    EXPECT_EQ(h.lines.back(), "link made: Source #1.value -> Add #2.b");
}

TEST(NodeEditor, DraggingFromAnInletToAnOutletConnectsThemToo) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId add = h.dropNode(NodeKind::Add, {.x = 100, .y = 100});
    const NodeId result = h.dropNode(NodeKind::Result, {.x = 330, .y = 200});
    ASSERT_EQ(h.canvas->nodes().nodes().size(), 2U);
    h.drag(h.inletAt(result, 0), h.outletAt(add, 0));
    ASSERT_EQ(h.canvas->nodes().links().size(), 1U);
    EXPECT_EQ(h.lines.back(), "link made: Add #1.sum -> Result #2.value");
}

TEST(NodeEditor, AWireDroppedOnNothingOrTheSameSideMakesNoLink) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId one = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    // An Add, so a wire wrongly taken from an outlet to an outlet would find an inlet 0 there.
    const NodeId two = h.dropNode(NodeKind::Add, {.x = 330, .y = 250});
    ASSERT_EQ(h.canvas->nodes().nodes().size(), 2U);
    const std::size_t logged = h.lines.size();
    h.drag(h.outletAt(one, 0), {.x = 350, .y = 50});
    h.drag(h.outletAt(one, 0), h.outletAt(two, 0));
    EXPECT_TRUE(h.canvas->nodes().links().empty());
    EXPECT_EQ(h.lines.size(), logged);
}

TEST(NodeEditor, AConnectedInletGivesUpItsWireToBeDroppedElsewhereOrNowhere) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId source = h.dropNode(NodeKind::Source, {.x = 90, .y = 80});
    const NodeId add = h.dropNode(NodeKind::Add, {.x = 300, .y = 150});
    ASSERT_EQ(h.canvas->nodes().nodes().size(), 2U);
    h.drag(h.outletAt(source, 0), h.inletAt(add, 0));
    ASSERT_EQ(h.canvas->nodes().links().size(), 1U);

    // From inlet a to inlet b: the wire moves.
    h.drag(h.inletAt(add, 0), h.inletAt(add, 1));
    ASSERT_EQ(h.canvas->nodes().links().size(), 1U);
    EXPECT_EQ(h.canvas->nodes().links().front().to,
              (viewport_demo::PortRef{.node = add, .port = 1}));
    EXPECT_EQ(h.lines.at(h.lines.size() - 2), "link removed: Source #1.value -> Add #2.a");
    EXPECT_EQ(h.lines.back(), "link made: Source #1.value -> Add #2.b");

    // From inlet b to empty canvas: the wire is gone.
    h.drag(h.inletAt(add, 1), {.x = 400, .y = 380});
    EXPECT_TRUE(h.canvas->nodes().links().empty());
    EXPECT_EQ(h.lines.back(), "link removed: Source #1.value -> Add #2.b");
}

TEST(NodeEditor, ALinkThatWouldCloseALoopIsRefused) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId first = h.dropNode(NodeKind::Add, {.x = 100, .y = 100});
    const NodeId second = h.dropNode(NodeKind::Add, {.x = 330, .y = 250});
    ASSERT_EQ(h.canvas->nodes().nodes().size(), 2U);
    h.drag(h.outletAt(first, 0), h.inletAt(second, 0));
    h.drag(h.outletAt(second, 0), h.inletAt(first, 0));
    EXPECT_EQ(h.canvas->nodes().links().size(), 1U);
    EXPECT_EQ(h.lines.back(), "link refused: Add #2.sum -> Add #1.a would close a loop");
}

/// The meshes `canvas` paints at a wire's width: one per wire.
std::vector<coil::render::Mesh> wireMeshes(const viewport_demo::NodeCanvas& canvas) {
    coil::render::DrawList list;
    canvas.paintTree(list);
    std::vector<coil::render::Mesh> found;
    for (const auto& command : list.commands()) {
        if (const auto* mesh = std::get_if<coil::render::FillMesh>(&command);
            mesh != nullptr && mesh->mesh.halfWidth == kWireWidth / 2.0F) {
            found.push_back(mesh->mesh);
        }
    }
    return found;
}

TEST(NodeEditor, PaintsEachWireAsOneStrokedCurveBetweenThePorts) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId source = h.dropNode(NodeKind::Source, {.x = 90, .y = 80});
    const NodeId result = h.dropNode(NodeKind::Result, {.x = 330, .y = 200});
    ASSERT_EQ(h.canvas->nodes().nodes().size(), 2U);
    EXPECT_TRUE(wireMeshes(*h.canvas).empty());
    h.drag(h.outletAt(source, 0), h.inletAt(result, 0));
    const Point from = h.outletAt(source, 0);
    const Point to = h.inletAt(result, 0);
    const std::array<Point, 4> curve = coil::widgets::wireCurve(from, to);
    coil::render::Path path;
    path.moveTo(curve.at(0)).cubicTo(curve.at(1), curve.at(2), curve.at(3));
    const coil::render::Mesh expected = coil::render::tessellateStroke(
        path, coil::render::StrokeStyle{.width = kWireWidth,
                                        .cap = coil::render::LineCap::Round,
                                        .join = coil::render::LineJoin::Round});
    const auto painted = wireMeshes(*h.canvas);
    ASSERT_EQ(painted.size(), 1U);
    EXPECT_EQ(painted.front(), expected);
}

TEST(NodeEditor, AClickOnANodeSelectsOnlyItAndAClickOnTheEmptyCanvasClearsTheSelection) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    const NodeId b = h.dropNode(NodeKind::Result, {.x = 300, .y = 300});
    h.click(header(h, a));
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{a});
    EXPECT_EQ(h.lines.back(), "selected: Source #1");
    h.click(header(h, b));
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{b});
    h.click({.x = 400, .y = 30});
    EXPECT_TRUE(h.canvas->selection().empty());
    EXPECT_EQ(h.lines.back(), "selection cleared");
}

TEST(NodeEditor, ShiftClicksAddAndRemoveNodesFromTheSelection) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    const NodeId b = h.dropNode(NodeKind::Result, {.x = 300, .y = 300});
    h.click(header(h, a));
    h.click(header(h, b), true);
    EXPECT_EQ(h.canvas->selection(), (std::vector<NodeId>{a, b}));
    EXPECT_EQ(h.lines.back(), "selected: Source #1, Result #2");
    h.click(header(h, a), true);
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{b});
}

TEST(NodeEditor, ARectangleDraggedOnTheEmptyCanvasSelectsTheNodesItTouches) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100}); // (25, 71) 150 x 58
    const NodeId b = h.dropNode(NodeKind::Add, {.x = 300, .y = 120});    // (225, 79) 150 x 82
    const NodeId c = h.dropNode(NodeKind::Result, {.x = 200, .y = 330}); // (125, 301) 150 x 58
    h.press({.x = 10, .y = 10}, PointerButton::Primary);
    h.move({.x = 230, .y = 90});
    EXPECT_EQ(h.canvas->marqueeBounds(),
              (std::optional<Rect>{Rect{.origin = {.x = 10, .y = 10}, .size = {220, 80}}}));
    EXPECT_EQ(h.canvas->selection(), (std::vector<NodeId>{a, b})); // live, as it is dragged
    h.release({.x = 230, .y = 90}, PointerButton::Primary);
    EXPECT_EQ(h.canvas->marqueeBounds(), std::nullopt);
    EXPECT_EQ(h.canvas->selection(), (std::vector<NodeId>{a, b}));
    EXPECT_EQ(h.lines.back(), "selected: Source #1, Add #2");

    // Shift adds to the selection; without it, a new rectangle starts over.
    h.drag({.x = 120, .y = 395}, {.x = 130, .y = 350}, PointerButton::Primary, true);
    EXPECT_EQ(h.canvas->selection(), (std::vector<NodeId>{a, b, c}));
    h.drag({.x = 120, .y = 395}, {.x = 130, .y = 350}, PointerButton::Primary);
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{c});
}

TEST(NodeEditor, DraggingASelectedNodeMovesTheWholeSelection) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    const NodeId b = h.dropNode(NodeKind::Result, {.x = 300, .y = 300});
    const NodeId c = h.dropNode(NodeKind::Add, {.x = 300, .y = 100});
    h.canvas->selectAll();
    h.click(header(h, c), true); // deselects c
    const Rect beforeA = h.nodeBounds(a);
    const Rect beforeB = h.nodeBounds(b);
    const Rect beforeC = h.nodeBounds(c);
    const Point grab = header(h, b);
    h.drag(grab, {.x = grab.x + 50, .y = grab.y - 70});
    EXPECT_EQ(h.nodeBounds(a).origin, (Point{.x = beforeA.left() + 50, .y = beforeA.top() - 70}));
    EXPECT_EQ(h.nodeBounds(b).origin, (Point{.x = beforeB.left() + 50, .y = beforeB.top() - 70}));
    EXPECT_EQ(h.nodeBounds(c).origin, beforeC.origin);
    EXPECT_EQ(h.lines.back(), "nodes moved: 2 by (50, -70)");
}

TEST(NodeEditor, NodesDropUnderThePointerWhereverTheViewIs) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    const Rect before = h.nodeBounds(a);
    h.drag({.x = 300, .y = 300}, {.x = 340, .y = 250}, PointerButton::Middle);
    EXPECT_EQ(h.canvas->scrollOffset(), (Point{.x = -40, .y = 50}));
    EXPECT_EQ(h.nodeBounds(a).origin, (Point{.x = before.left() + 40, .y = before.top() - 50}));
    h.wheel({.x = 200, .y = 200}, 0.0F, -3.0F);
    EXPECT_LT(h.canvas->zoom(), 1.0F);
    const NodeId b = h.dropNode(NodeKind::Result, {.x = 200, .y = 200});
    EXPECT_NEAR(centre(h.nodeBounds(b)).x, 200.0F, 0.5F);
    EXPECT_NEAR(centre(h.nodeBounds(b)).y, 200.0F, 0.5F);
}

TEST(NodeEditor, ASecondaryClickOnTheEmptyCanvasAsksForAMenuThere) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    static_cast<void>(h.dropNode(NodeKind::Source, {.x = 100, .y = 100}));
    std::vector<viewport_demo::CanvasMenuTarget> targets;
    h.canvas->setOnContextMenu(
        [&targets](const viewport_demo::CanvasMenuTarget& target) { targets.push_back(target); });

    h.press({.x = 400, .y = 30}, PointerButton::Secondary);
    h.secondaryRelease({.x = 400, .y = 30});
    ASSERT_EQ(targets.size(), 1U);
    EXPECT_EQ(targets.back().node, std::nullopt);
    EXPECT_EQ(targets.back().position, (Point{.x = 400, .y = 30}));
    EXPECT_EQ(targets.back().window, kWindow);
}

TEST(NodeEditor, ASecondaryClickOnAnUnselectedNodeSelectsItFirst) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    const NodeId b = h.dropNode(NodeKind::Result, {.x = 300, .y = 300});
    std::vector<viewport_demo::CanvasMenuTarget> targets;
    h.canvas->setOnContextMenu(
        [&targets](const viewport_demo::CanvasMenuTarget& target) { targets.push_back(target); });
    h.click(header(h, a));
    h.press(header(h, b), PointerButton::Secondary);
    h.secondaryRelease(header(h, b));
    ASSERT_EQ(targets.size(), 1U);
    EXPECT_EQ(targets.back().node, std::optional<NodeId>{b});
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{b}); // selected first
}

TEST(NodeEditor, ASecondaryClickOnASelectedNodeKeepsTheWholeSelection) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    const NodeId b = h.dropNode(NodeKind::Result, {.x = 300, .y = 300});
    std::vector<viewport_demo::CanvasMenuTarget> targets;
    h.canvas->setOnContextMenu(
        [&targets](const viewport_demo::CanvasMenuTarget& target) { targets.push_back(target); });
    h.canvas->selectAll();
    h.press(header(h, a), PointerButton::Secondary);
    h.secondaryRelease(header(h, a));
    EXPECT_EQ(h.canvas->selection(), (std::vector<NodeId>{a, b})); // already selected: kept
    ASSERT_EQ(targets.size(), 1U);
    EXPECT_EQ(targets.back().node, std::optional<NodeId>{a});
}

TEST(NodeEditor, ASecondaryDragOnlyPansAndAsksForNoMenu) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    std::vector<viewport_demo::CanvasMenuTarget> targets;
    h.canvas->setOnContextMenu(
        [&targets](const viewport_demo::CanvasMenuTarget& target) { targets.push_back(target); });
    h.press({.x = 400, .y = 30}, PointerButton::Secondary);
    h.move({.x = 380, .y = 40});
    h.secondaryRelease({.x = 380, .y = 40});
    EXPECT_TRUE(targets.empty());
    EXPECT_EQ(h.canvas->scrollOffset(), (Point{.x = 20, .y = -10}));
}

TEST(NodeEditor, TheMinimapShowsOnlyWhileANodeIsOutOfViewAndAPressThereCentresTheView) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100}); // canvas (25, 71)
    EXPECT_EQ(h.canvas->minimapBounds(), std::nullopt);
    h.canvas->setScrollOffset({.x = 300, .y = 0}); // a is now left of the view
    // The canvas is 440 x 400: the minimap is 168 x 112, 10 in from its bottom-right corner.
    EXPECT_EQ(h.canvas->minimapBounds(),
              (std::optional<Rect>{Rect{.origin = {.x = 262, .y = 278}, .size = {168, 112}}}));
    ASSERT_TRUE(h.canvas->minimapViewBounds().has_value());
    const Rect view = h.canvas->minimapViewBounds().value_or(Rect{});
    // The map holds the node and the view; the view is 440 x 400 of it.
    EXPECT_NEAR(view.size.width / view.size.height, 440.0F / 400.0F, 0.01F);

    // A press on the node's spot in the map centres the view on it.
    const Point onView = centre(view);
    h.press(onView, PointerButton::Primary);
    h.release(onView, PointerButton::Primary);
    EXPECT_NEAR(h.canvas->scrollOffset().x, 300.0F, 1.0F); // its own centre: no move
    const float scale = view.size.width / 440.0F;
    const Point nodeCentre{.x = view.left() + ((25.0F + 75.0F - 300.0F) * scale),
                           .y = view.top() + ((71.0F + 29.0F) * scale)};
    h.click(nodeCentre);
    EXPECT_NEAR(h.canvas->scrollOffset().x, 100.0F - 220.0F, 2.0F);
    EXPECT_NEAR(h.canvas->scrollOffset().y, 100.0F - 200.0F, 2.0F);
    EXPECT_EQ(h.canvas->minimapBounds(), std::nullopt); // all in view again
    EXPECT_TRUE(h.canvas->selection().empty());         // the press did not reach the canvas
    static_cast<void>(a);
}

TEST(NodeEditor, DraggingInTheMinimapKeepsItsMapSteady) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    static_cast<void>(h.dropNode(NodeKind::Source, {.x = 100, .y = 100}));
    h.canvas->setScrollOffset({.x = 600, .y = 0});
    ASSERT_TRUE(h.canvas->minimapViewBounds().has_value());
    const Rect view = h.canvas->minimapViewBounds().value_or(Rect{});
    const Point start = centre(view);
    h.press(start, PointerButton::Primary);
    const float scale = view.size.width / 440.0F;
    h.move({.x = start.x - (100.0F * scale), .y = start.y});
    EXPECT_NEAR(h.canvas->scrollOffset().x, 500.0F, 1.0F);
    h.move({.x = start.x - (200.0F * scale), .y = start.y});
    EXPECT_NEAR(h.canvas->scrollOffset().x, 400.0F, 1.0F);
    h.release({.x = start.x - (200.0F * scale), .y = start.y}, PointerButton::Primary);
}

TEST(NodeEditor, MenuActionsDeleteDuplicateAndDisconnectTheSelection) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId source = h.dropNode(NodeKind::Source, {.x = 90, .y = 80});
    const NodeId add = h.dropNode(NodeKind::Add, {.x = 260, .y = 120});
    const NodeId result = h.dropNode(NodeKind::Result, {.x = 330, .y = 300});
    h.drag(h.outletAt(source, 0), h.inletAt(add, 0));
    h.drag(h.outletAt(add, 0), h.inletAt(result, 0));
    ASSERT_EQ(h.canvas->nodes().links().size(), 2U);

    h.click(header(h, add));
    EXPECT_EQ(h.canvas->disconnectSelection(), 2U);
    EXPECT_EQ(h.lines.back(), "links removed: 2 from Add #2");
    EXPECT_TRUE(h.canvas->nodes().links().empty());
    EXPECT_EQ(h.canvas->disconnectSelection(), 0U);

    const Rect addBounds = h.nodeBounds(add);
    EXPECT_EQ(h.canvas->duplicateSelection(), 1U);
    EXPECT_EQ(h.lines.back(), "duplicated: Add #2 as Add #4");
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{4});
    EXPECT_EQ(h.nodeBounds(4).origin,
              (Point{.x = addBounds.left() + viewport_demo::kDuplicateOffset.x,
                     .y = addBounds.top() + viewport_demo::kDuplicateOffset.y}));

    h.drag(h.outletAt(source, 0), h.inletAt(add, 0));
    h.click(header(h, add));
    h.click(header(h, result), true);
    EXPECT_EQ(h.canvas->deleteSelection(), 2U);
    EXPECT_EQ(h.lines.back(), "deleted: Add #2, Result #3");
    EXPECT_EQ(h.canvas->nodes().nodes().size(), 2U);
    EXPECT_TRUE(h.canvas->nodes().links().empty());
    EXPECT_TRUE(h.canvas->selection().empty());
    EXPECT_EQ(h.canvas->deleteSelection(), 0U);
}

TEST(NodeEditor, FrameAllCentresTheNodesInTheView) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100}); // canvas (25, 71)
    const NodeId b = h.dropNode(NodeKind::Result, {.x = 300, .y = 300}); // canvas (225, 271)
    h.canvas->setScrollOffset({.x = 900, .y = -700});
    h.canvas->frameAll();
    // Nodes span (25, 71) to (375, 329): centre (200, 200), the view's centre is (220, 200).
    EXPECT_EQ(h.canvas->scrollOffset(), (Point{.x = -20, .y = 0}));
    EXPECT_EQ(h.canvas->minimapBounds(), std::nullopt);
    static_cast<void>(a);
    static_cast<void>(b);
}

[[nodiscard]] coil::render::DrawList paintOf(const Harness& h) {
    coil::render::DrawList list;
    h.canvas->paintTree(list);
    return list;
}

// Counts the StrokeBorders painted in one colour, and of one width if given.
[[nodiscard]] std::size_t bordersIn(const coil::render::DrawList& list, std::uint32_t rgba,
                                    std::optional<float> width = std::nullopt) {
    const coil::render::Paint paint{coil::render::Color::fromHex(rgba)};
    std::size_t found = 0;
    for (const auto& command : list.commands()) {
        const auto* border = std::get_if<coil::render::StrokeBorder>(&command);
        if (border != nullptr && border->paint == paint &&
            (!width || border->width == width.value_or(0.0F))) {
            ++found;
        }
    }
    return found;
}

constexpr std::uint32_t kSelectedRgba = 0x4C9AFFFFU;

TEST(NodeEditor, PaintsTheSelectionAndTheRectangle) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId a = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    h.click(header(h, a));
    EXPECT_EQ(bordersIn(paintOf(h), kSelectedRgba, 2.0F), 1U);

    h.press({.x = 400, .y = 30}, PointerButton::Primary);
    h.move({.x = 420, .y = 60});
    EXPECT_EQ(bordersIn(paintOf(h), kSelectedRgba, 1.0F), 1U);
    h.release({.x = 420, .y = 60}, PointerButton::Primary);
    EXPECT_EQ(bordersIn(paintOf(h), kSelectedRgba, 1.0F), 0U);
}

TEST(NodeEditor, PaintsTheMinimapViewOnlyWhileANodeIsOutOfView) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    static_cast<void>(h.dropNode(NodeKind::Source, {.x = 100, .y = 100}));
    EXPECT_EQ(bordersIn(paintOf(h), 0xE8E8ECFFU), 0U);
    h.canvas->setScrollOffset({.x = 500, .y = 0});
    EXPECT_EQ(bordersIn(paintOf(h), 0xE8E8ECFFU), 1U);
}

} // namespace
