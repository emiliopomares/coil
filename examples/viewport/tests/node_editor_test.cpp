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
#include <coil/render/draw_list.hpp>
#include <coil/render/testing/fake_text_engine.hpp>

#include <gtest/gtest.h>

#include <cstddef>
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
        Expected<std::unique_ptr<NodeCanvas>> madeCanvas =
            NodeCanvas::create(context, engine, font, 10.0F,
                               [this](const std::string& line) { lines.push_back(line); });
        EXPECT_TRUE(madeCanvas.has_value());
        if (!madeCanvas) {
            return;
        }
        EXPECT_TRUE((*madeCanvas)
                        ->setModifiers(ModifierChain{}.then(
                            coil::layout::padding(Insets{.right = kPaletteWidth}))));
        canvas = &root.addChild(std::move(*madeCanvas));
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

    /// Presses at `from`, moves halfway and to `to`, and releases there.
    void drag(Point from, Point to) {
        press(from);
        move(Point{.x = (from.x + to.x) / 2.0F, .y = (from.y + to.y) / 2.0F});
        move(to);
        release(to);
    }

    /// Drags palette row `kind` to `at`; the id of the node it added (0, and a failure, if none).
    NodeId dropNode(NodeKind kind, Point at) {
        const std::size_t before = canvas->graph().nodes().size();
        drag(centre(palette->rowBounds(static_cast<std::size_t>(kind))), at);
        if (canvas->graph().nodes().size() != before + 1) {
            ADD_FAILURE() << "no node added";
            return 0;
        }
        return canvas->graph().nodes().back().id;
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
    ASSERT_EQ(h.canvas->graph().nodes().size(), 1U);
    const viewport_demo::Node& node = *h.canvas->graph().find(add);
    EXPECT_EQ(node.kind, NodeKind::Add);
    EXPECT_EQ(centre(h.canvas->nodeBounds(add)), (Point{.x = 200, .y = 150}));
    EXPECT_EQ(h.lines, std::vector<std::string>{"node added: Add #1 at (125, 109)"});
    EXPECT_FALSE(h.canvas->previewBounds().has_value());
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
    ASSERT_TRUE(h.canvas->previewBounds().has_value());
    EXPECT_EQ(centre(h.canvas->previewBounds().value_or(Rect{})), (Point{.x = 100, .y = 100}));
    h.move(row); // back over the palette
    EXPECT_FALSE(h.canvas->previewBounds().has_value());
    h.release(row);
    EXPECT_TRUE(h.canvas->graph().nodes().empty());
    EXPECT_TRUE(h.lines.empty());
}

TEST(NodeEditor, AClickOnARowAddsNothing) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const Point row = centre(h.palette->rowBounds(1));
    h.press(row);
    h.release(row);
    EXPECT_TRUE(h.canvas->graph().nodes().empty());
}

TEST(NodeEditor, DraggingANodeMovesItAndPutsItOnTop) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId first = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    const NodeId second = h.dropNode(NodeKind::Result, {.x = 300, .y = 300});
    ASSERT_EQ(h.canvas->graph().nodes().size(), 2U);
    const Rect before = h.canvas->nodeBounds(first);
    const Point grab{.x = before.left() + 30, .y = before.top() + 10}; // on the header
    h.drag(grab, {.x = grab.x + 50, .y = grab.y + 70});
    EXPECT_EQ(h.canvas->nodeBounds(first).origin,
              (Point{.x = before.left() + 50, .y = before.top() + 70}));
    EXPECT_EQ(h.canvas->graph().nodes().back().id, first);
    EXPECT_EQ(h.canvas->graph().nodes().front().id, second);
    EXPECT_EQ(h.lines.back(), "node moved: Source #1 to (75, 141)");
}

TEST(NodeEditor, DraggingFromAnOutletToAnInletConnectsThem) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId source = h.dropNode(NodeKind::Source, {.x = 90, .y = 80});
    const NodeId add = h.dropNode(NodeKind::Add, {.x = 300, .y = 150});
    ASSERT_EQ(h.canvas->graph().nodes().size(), 2U);
    const Point outlet = h.canvas->outletAt(source, 0);
    const Point inlet = h.canvas->inletAt(add, 1);
    h.press(outlet);
    h.move({.x = 200, .y = 120});
    EXPECT_TRUE(h.canvas->wiring());
    h.move({.x = inlet.x + 4, .y = inlet.y - 3}); // within the port's reach
    h.release({.x = inlet.x + 4, .y = inlet.y - 3});
    EXPECT_FALSE(h.canvas->wiring());
    ASSERT_EQ(h.canvas->graph().links().size(), 1U);
    EXPECT_EQ(h.canvas->graph().links().front(),
              (Link{.from = {.node = source}, .to = {.node = add, .port = 1}}));
    EXPECT_EQ(h.lines.back(), "link made: Source #1.value -> Add #2.b");
}

TEST(NodeEditor, DraggingFromAnInletToAnOutletConnectsThemToo) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId add = h.dropNode(NodeKind::Add, {.x = 100, .y = 100});
    const NodeId result = h.dropNode(NodeKind::Result, {.x = 330, .y = 200});
    ASSERT_EQ(h.canvas->graph().nodes().size(), 2U);
    h.drag(h.canvas->inletAt(result, 0), h.canvas->outletAt(add, 0));
    ASSERT_EQ(h.canvas->graph().links().size(), 1U);
    EXPECT_EQ(h.lines.back(), "link made: Add #1.sum -> Result #2.value");
}

TEST(NodeEditor, AWireDroppedOnNothingOrTheSameSideMakesNoLink) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId one = h.dropNode(NodeKind::Source, {.x = 100, .y = 100});
    // An Add, so a wire wrongly taken from an outlet to an outlet would find an inlet 0 there.
    const NodeId two = h.dropNode(NodeKind::Add, {.x = 330, .y = 250});
    ASSERT_EQ(h.canvas->graph().nodes().size(), 2U);
    const std::size_t logged = h.lines.size();
    h.drag(h.canvas->outletAt(one, 0), {.x = 350, .y = 50});
    h.drag(h.canvas->outletAt(one, 0), h.canvas->outletAt(two, 0));
    EXPECT_TRUE(h.canvas->graph().links().empty());
    EXPECT_EQ(h.lines.size(), logged);
}

TEST(NodeEditor, AConnectedInletGivesUpItsWireToBeDroppedElsewhereOrNowhere) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId source = h.dropNode(NodeKind::Source, {.x = 90, .y = 80});
    const NodeId add = h.dropNode(NodeKind::Add, {.x = 300, .y = 150});
    ASSERT_EQ(h.canvas->graph().nodes().size(), 2U);
    h.drag(h.canvas->outletAt(source, 0), h.canvas->inletAt(add, 0));
    ASSERT_EQ(h.canvas->graph().links().size(), 1U);

    // From inlet a to inlet b: the wire moves.
    h.drag(h.canvas->inletAt(add, 0), h.canvas->inletAt(add, 1));
    ASSERT_EQ(h.canvas->graph().links().size(), 1U);
    EXPECT_EQ(h.canvas->graph().links().front().to,
              (viewport_demo::PortRef{.node = add, .port = 1}));
    EXPECT_EQ(h.lines.at(h.lines.size() - 2), "link removed: Source #1.value -> Add #2.a");
    EXPECT_EQ(h.lines.back(), "link made: Source #1.value -> Add #2.b");

    // From inlet b to empty canvas: the wire is gone.
    h.drag(h.canvas->inletAt(add, 1), {.x = 400, .y = 380});
    EXPECT_TRUE(h.canvas->graph().links().empty());
    EXPECT_EQ(h.lines.back(), "link removed: Source #1.value -> Add #2.b");
}

TEST(NodeEditor, ALinkThatWouldCloseALoopIsRefused) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId first = h.dropNode(NodeKind::Add, {.x = 100, .y = 100});
    const NodeId second = h.dropNode(NodeKind::Add, {.x = 330, .y = 250});
    ASSERT_EQ(h.canvas->graph().nodes().size(), 2U);
    h.drag(h.canvas->outletAt(first, 0), h.canvas->inletAt(second, 0));
    h.drag(h.canvas->outletAt(second, 0), h.canvas->inletAt(first, 0));
    EXPECT_EQ(h.canvas->graph().links().size(), 1U);
    EXPECT_EQ(h.lines.back(), "link refused: Add #2.sum -> Add #1.a would close a loop");
}

TEST(NodeEditor, PaintsWiresAsDiscsBetweenThePorts) {
    Harness h;
    ASSERT_NE(h.palette, nullptr);
    const NodeId source = h.dropNode(NodeKind::Source, {.x = 90, .y = 80});
    const NodeId result = h.dropNode(NodeKind::Result, {.x = 330, .y = 200});
    ASSERT_EQ(h.canvas->graph().nodes().size(), 2U);
    const auto discs = [&h] {
        coil::render::DrawList list;
        h.canvas->paintTree(list);
        std::size_t count = 0;
        for (const auto& command : list.commands()) {
            if (const auto* rounded = std::get_if<coil::render::FillRoundedRect>(&command);
                rounded != nullptr && rounded->rect.size.width == viewport_demo::kWireWidth) {
                ++count;
            }
        }
        return count;
    };
    EXPECT_EQ(discs(), 0U);
    h.drag(h.canvas->outletAt(source, 0), h.canvas->inletAt(result, 0));
    const Point from = h.canvas->outletAt(source, 0);
    const Point to = h.canvas->inletAt(result, 0);
    EXPECT_EQ(discs(), viewport_demo::wirePoints(from, to, viewport_demo::kWireSpacing).size());
}

} // namespace
