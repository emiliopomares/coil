// The canvas: wiring, sliders, selection and moving as undo steps, and the zooming view.
#include "canvas.hpp"
#include "document.hpp"
#include "material_graph.hpp"
#include "node_layout.hpp"
#include "theme.hpp"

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
#include <coil/render/surface.hpp>
#include <coil/render/testing/fake_text_engine.hpp>
#include <coil/widgets/graph_canvas.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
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
using coil::render::DrawList;
using coil::render::DrawSurface;
using coil::render::SurfaceId;
using material_editor::CanvasRequests;
using material_editor::Document;
using material_editor::Link;
using material_editor::MaterialCanvas;
using material_editor::MaterialGraph;
using material_editor::Node;
using material_editor::NodeId;
using material_editor::NodeKind;
using material_editor::Port;

constexpr WindowId kWindow{.value = 1};
constexpr coil::platform::PointerId kMouse{.value = 1};

class Box final : public coil::core::Widget {
public:
    explicit Box(coil::core::UiContext& ui)
        : Widget(ui) {}
};

/// What the canvas asked for: an add menu (where, and for which port), files dropped.
struct Asked {
    std::vector<std::pair<Point, std::optional<Port>>> addMenus;
    std::vector<Point> nodeMenus;
    std::vector<NodeId> images;
    std::vector<std::optional<NodeId>> dropsOnto;
    std::vector<std::string> lines;
};

Point middle(Rect rect) {
    return {.x = rect.left() + (rect.size.width / 2.0F),
            .y = rect.top() + (rect.size.height / 2.0F)};
}

/// A 1000 x 800 canvas at (0, 0) over an empty document.
struct Harness {
    Harness() {
        canvas = &root.addChild(
            std::make_unique<MaterialCanvas>(context, document, engine, engine.addFont({})));
        canvas->setRequests(CanvasRequests{
            .addNodeMenu =
                [this](WindowId, Point at, std::optional<Port> wire) {
                    asked.addMenus.emplace_back(at, wire);
                },
            .nodeMenu = [this](WindowId, Point at) { asked.nodeMenus.push_back(at); },
            .chooseImage = [this](NodeId id) { asked.images.push_back(id); },
            .dropFiles = [this](const std::vector<std::string>&, Point,
                                std::optional<NodeId> onto) { asked.dropsOnto.push_back(onto); },
            .viewChanged = {},
            .report = [this](std::string line) { asked.lines.push_back(std::move(line)); }});
        document.setOnChanged([this] { canvas->documentChanged(); });
        EXPECT_TRUE(coil::layout::layoutRoot(root, Size{.width = 1000.0F, .height = 800.0F}));
    }

    NodeId add(NodeKind kind, Point at) {
        NodeId id = 0;
        document.change("Add node", [&](MaterialGraph& graph) { id = graph.add(kind, at); });
        return id;
    }

    [[nodiscard]] const Node& node(NodeId id) const {
        const Node* const found = document.graph().find(id);
        EXPECT_NE(found, nullptr);
        static const Node kNone{};
        return found != nullptr ? *found : kNone;
    }

    [[nodiscard]] Point portAt(coil::widgets::GraphPort port) const {
        const std::optional<Point> at = canvas->portPoint(port);
        EXPECT_TRUE(at.has_value());
        return at.value_or(Point{});
    }

    [[nodiscard]] Point outlet(NodeId id) const {
        return portAt({.node = id, .index = 0, .isOutlet = true});
    }

    [[nodiscard]] Point inlet(NodeId id, std::size_t index) const {
        return portAt({.node = id, .index = index, .isOutlet = false});
    }

    [[nodiscard]] Point title(NodeId id) const {
        const Point corner = node(id).position;
        return canvas->view().toWindow(Point{.x = corner.x + 60.0F, .y = corner.y + 12.0F});
    }

    /// The point `along` (0 to 1) setting `index`'s slider.
    [[nodiscard]] Point slider(NodeId id, std::size_t index, float along) const {
        const Rect track = canvas->view().toWindow(fieldRect(node(id), index));
        return {.x = track.left() + (track.size.width * along), .y = middle(track).y};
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

    void click(Point at, bool shift = false) {
        press(at, PointerButton::Primary, shift);
        release(at);
    }

    void wheel(Point at, float steps) {
        static_cast<void>(router.route(
            coil::core::Scroll{.window = kWindow, .position = at, .deltaX = 0, .deltaY = steps}));
    }

    void askMenu(Point at) {
        static_cast<void>(
            router.route(coil::core::OpenContextMenu{.window = kWindow, .position = at}));
    }

    [[nodiscard]] DrawList painted() const {
        DrawList list;
        root.paintTree(list);
        return list;
    }

    coil::core::UiContext context;
    coil::render::testing::FakeTextEngine engine;
    Document document;
    Box root{context};
    coil::core::IntentRouter router{context, root.handle()};
    MaterialCanvas* canvas = nullptr;
    Asked asked;
};

/// The texts `list` draws.
std::vector<std::string> textsOf(const DrawList& list) {
    std::vector<std::string> texts;
    for (const auto& command : list.commands()) {
        if (const auto* run = std::get_if<coil::render::DrawGlyphRun>(&command)) {
            std::string text;
            for (const auto& glyph : run->run.glyphs) {
                text.push_back(static_cast<char>(glyph.glyph.value));
            }
            texts.push_back(std::move(text));
        }
    }
    return texts;
}

/// The surfaces `list` draws, and where.
std::vector<DrawSurface> surfacesOf(const DrawList& list) {
    std::vector<DrawSurface> surfaces;
    for (const auto& command : list.commands()) {
        if (const auto* surface = std::get_if<DrawSurface>(&command)) {
            surfaces.push_back(*surface);
        }
    }
    return surfaces;
}

/// How many paths (wires) `list` draws in `color`.
std::size_t wiresOf(const DrawList& list, coil::render::Color color) {
    return static_cast<std::size_t>(
        std::ranges::count_if(list.commands(), [color](const auto& command) {
            const auto* mesh = std::get_if<coil::render::FillMesh>(&command);
            return mesh != nullptr && mesh->paint == coil::render::Paint{color};
        }));
}

TEST(MaterialCanvas, DraggingBetweenPortsConnectsThemAsOneUndoStep) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 20, .y = 20});
    const NodeId invert = h.add(NodeKind::Invert, {.x = 400, .y = 20});
    const Link wire{.from = color, .to = invert, .inlet = 0};
    h.drag(h.outlet(color), h.inlet(invert, 0));
    EXPECT_EQ(h.document.graph().links(), std::vector<Link>{wire});
    EXPECT_EQ(h.asked.lines.back(), "linked: Color #1 -> Invert #2.Color");
    EXPECT_EQ(h.document.undoLabel(), "Connect");
    EXPECT_TRUE(h.document.undo());
    EXPECT_TRUE(h.document.graph().links().empty());
    h.drag(h.inlet(invert, 0), h.outlet(color));
    EXPECT_EQ(h.document.graph().links(), std::vector<Link>{wire}) << "from either end";
}

TEST(MaterialCanvas, WiresOnlyLandOnPortsThatFit) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 20, .y = 20});
    const NodeId image = h.add(NodeKind::Image, {.x = 400, .y = 20});
    h.press(h.outlet(color));
    h.move(h.inlet(image, 0));
    EXPECT_EQ(wiresOf(h.painted(), material_editor::theme::kPending), 1U);
    h.release(h.inlet(image, 0));
    EXPECT_TRUE(h.document.graph().links().empty()) << "a colour is not a UV";
    EXPECT_EQ(h.document.undoLabel(), "Add node") << "and nothing to undo";
    EXPECT_TRUE(h.asked.addMenus.empty()) << "it was dropped on a node";
    EXPECT_TRUE(h.asked.lines.empty()) << "and nothing is said to be linked";
}

TEST(MaterialCanvas, ANodeHidesThePortsUnderIt) {
    Harness h;
    const NodeId under = h.add(NodeKind::Color, {.x = 100, .y = 100});
    const NodeId over = h.add(NodeKind::Color, {.x = 180, .y = 60});
    h.click(h.outlet(under));
    EXPECT_TRUE(h.asked.addMenus.empty()) << "no wire was started";
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{over});
}

TEST(MaterialCanvas, AShiftMarqueeAddsToTheSelection) {
    Harness h;
    const NodeId a = h.add(NodeKind::Invert, {.x = 40, .y = 40});
    const NodeId b = h.add(NodeKind::Invert, {.x = 560, .y = 40});
    h.canvas->select({b});
    h.press({.x = 5, .y = 5}, PointerButton::Primary, true);
    h.move({.x = 100, .y = 100});
    h.release({.x = 100, .y = 100});
    EXPECT_EQ(h.canvas->selection(), (std::vector<NodeId>{a, b}));
}

TEST(MaterialCanvas, ZoomingKeepsTheMiddleAndPanningFollowsThePointer) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 100, .y = 100});
    h.drag({.x = 900, .y = 700}, {.x = 700, .y = 500}, PointerButton::Middle);
    EXPECT_EQ(h.canvas->middle(), (Point{.x = 700, .y = 600}));
    h.canvas->setZoom(2.0F);
    EXPECT_EQ(h.canvas->middle(), (Point{.x = 700, .y = 600}));
    const Point before = h.title(color);
    h.drag({.x = 900, .y = 700}, {.x = 940, .y = 670}, PointerButton::Middle);
    EXPECT_EQ(h.title(color), (Point{.x = before.x + 40.0F, .y = before.y - 30.0F}));
}

TEST(MaterialCanvas, AConnectedInletGivesUpItsWire) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 20, .y = 20});
    const NodeId mix = h.add(NodeKind::Mix, {.x = 400, .y = 20});
    h.drag(h.outlet(color), h.inlet(mix, 0));
    h.drag(h.inlet(mix, 0), h.inlet(mix, 1));
    EXPECT_EQ(h.document.graph().links(),
              (std::vector<Link>{{.from = color, .to = mix, .inlet = 1}}));
    h.drag(h.inlet(mix, 1), {.x = 700, .y = 600});
    EXPECT_TRUE(h.document.graph().links().empty());
    EXPECT_EQ(h.document.undoLabel(), "Disconnect");
    EXPECT_TRUE(h.asked.addMenus.empty()) << "pulled off, not looking for a new node";
}

TEST(MaterialCanvas, AWireDroppedOnNothingAsksForANodeWhichComesConnected) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 20, .y = 20});
    const Point drop{.x = 500, .y = 400};
    h.drag(h.outlet(color), drop);
    ASSERT_EQ(h.asked.addMenus.size(), 1U);
    const std::optional<Port> wire = h.asked.addMenus.front().second;
    EXPECT_EQ(wire, (Port{.node = color, .inlet = std::nullopt}));
    const NodeId warp = h.canvas->addNode(NodeKind::Warp, h.canvas->view().toCanvas(drop), wire);
    EXPECT_EQ(h.document.graph().links(),
              (std::vector<Link>{{.from = color, .to = warp, .inlet = 1}}))
        << "into the first inlet that takes colours, past the UV one";
    EXPECT_EQ(h.inlet(warp, 1), drop) << "the port is where the wire was dropped";
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{warp});
    EXPECT_TRUE(h.document.undo());
    EXPECT_EQ(h.document.graph().nodes().size(), 1U) << "node and wire are one step";
    EXPECT_TRUE(h.canvas->selection().empty()) << "what is gone is not selected";
}

TEST(MaterialCanvas, DraggingASliderSetsItsValueLiveAndAsOneStep) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 20, .y = 20});
    h.press(h.slider(color, 1, 0.25F));
    EXPECT_NEAR(h.node(color).params.at(1), 0.25F, 1e-4F);
    h.move(h.slider(color, 1, 0.75F));
    EXPECT_NEAR(h.node(color).params.at(1), 0.75F, 1e-4F);
    h.move({.x = 900, .y = 700});
    EXPECT_EQ(h.node(color).params.at(1), 1.0F) << "past the end: the end";
    h.release({.x = 900, .y = 700});
    EXPECT_EQ(h.document.undoLabel(), "Set Green");
    EXPECT_TRUE(h.document.undo());
    EXPECT_EQ(h.node(color).params.at(1), 0.35F);
    const NodeId checker = h.add(NodeKind::Checker, {.x = 400, .y = 20});
    h.click(h.slider(checker, 0, 0.5F));
    EXPECT_EQ(h.node(checker).params.at(0), 17.0F) << "from 2 to 32";
}

TEST(MaterialCanvas, AnImageNodesButtonAsksForAPicture) {
    Harness h;
    const NodeId image = h.add(NodeKind::Image, {.x = 20, .y = 20});
    EXPECT_TRUE(std::ranges::any_of(textsOf(h.painted()), [](const std::string& text) {
        return text.starts_with("Choose PNG");
    }));
    h.click(h.slider(image, 0, 0.5F));
    EXPECT_EQ(h.asked.images, std::vector<NodeId>{image});
    h.document.change("Load picture", [&](MaterialGraph& graph) {
        graph.setImage(image, h.document.library().add("/pictures/brick.png", {}));
    });
    EXPECT_TRUE(std::ranges::contains(textsOf(h.painted()), std::string{"brick.png"}));
}

TEST(MaterialCanvas, ClickShiftClickAndMarqueeSelectAndADragMovesTheSelection) {
    Harness h;
    const NodeId a = h.add(NodeKind::Invert, {.x = 40, .y = 40});
    const NodeId b = h.add(NodeKind::Invert, {.x = 300, .y = 40});
    const NodeId c = h.add(NodeKind::Invert, {.x = 560, .y = 40});
    h.click(h.title(a));
    h.click(h.title(c), true);
    EXPECT_EQ(h.canvas->selection(), (std::vector<NodeId>{a, c}));
    h.drag(h.title(a), {.x = h.title(a).x + 30.0F, .y = h.title(a).y + 50.0F});
    EXPECT_EQ(h.node(a).position, (Point{.x = 70, .y = 90}));
    EXPECT_EQ(h.node(c).position, (Point{.x = 590, .y = 90}));
    EXPECT_EQ(h.node(b).position, (Point{.x = 300, .y = 40}));
    EXPECT_EQ(h.document.undoLabel(), "Move nodes");
    h.click(h.title(a), true);
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{c});
    h.drag({.x = 5, .y = 5}, {.x = 310, .y = 60});
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{b}) << "a now starts below the marquee";
    h.click({.x = 5, .y = 5});
    EXPECT_TRUE(h.canvas->selection().empty());
    EXPECT_EQ(h.document.undoLabel(), "Move nodes") << "clicks are not steps";
}

TEST(MaterialCanvas, DuplicatesKeepTheWiresBetweenThemAndDeleteTakesThemAway) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 20, .y = 20});
    const NodeId invert = h.add(NodeKind::Invert, {.x = 400, .y = 20});
    const NodeId after = h.add(NodeKind::Invert, {.x = 700, .y = 20});
    h.drag(h.outlet(color), h.inlet(invert, 0));
    h.drag(h.outlet(invert), h.inlet(after, 0));
    h.canvas->select({color, invert});
    h.canvas->duplicateSelection();
    const std::vector<NodeId> copies = h.canvas->selection();
    ASSERT_EQ(copies.size(), 2U);
    EXPECT_EQ(h.node(copies.at(0)).position, (Point{.x = 44, .y = 44}));
    EXPECT_EQ(h.document.graph().links().size(), 3U) << "only the wire inside the selection";
    EXPECT_EQ(h.document.graph().linkInto(copies.at(1), 0),
              (Link{.from = copies.at(0), .to = copies.at(1), .inlet = 0}));
    h.canvas->deleteSelection();
    EXPECT_EQ(h.document.graph().nodes().size(), 3U);
    EXPECT_EQ(h.document.graph().links().size(), 2U);
    EXPECT_TRUE(h.canvas->selection().empty());
    EXPECT_EQ(h.document.undoLabel(), "Delete nodes");
}

TEST(MaterialCanvas, TheWheelZoomsAroundThePointerAndEverythingFollows) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 100, .y = 100});
    const NodeId invert = h.add(NodeKind::Invert, {.x = 400, .y = 100});
    const Point at = h.outlet(color);
    h.wheel(at, 3.0F);
    EXPECT_NEAR(h.canvas->zoom(), 1.331F, 1e-3F);
    EXPECT_NEAR(h.outlet(color).x, at.x, 0.01F) << "what is under the pointer stays there";
    EXPECT_NEAR(h.outlet(color).y, at.y, 0.01F);
    h.drag(h.outlet(color), h.inlet(invert, 0));
    EXPECT_EQ(h.document.graph().links().size(), 1U) << "ports are pressed where they are drawn";
    h.wheel(at, 100.0F);
    EXPECT_EQ(h.canvas->zoom(), MaterialCanvas::kMaxZoom);
    h.wheel(at, -100.0F);
    EXPECT_EQ(h.canvas->zoom(), MaterialCanvas::kMinZoom);
}

TEST(MaterialCanvas, ASecondaryDragPansAndOnlyAClickAsksForAMenu) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 100, .y = 100});
    const Point before = h.title(color);
    h.drag({.x = 500, .y = 500}, {.x = 540, .y = 470}, PointerButton::Secondary);
    h.askMenu({.x = 540, .y = 470});
    EXPECT_EQ(h.title(color), (Point{.x = before.x + 40.0F, .y = before.y - 30.0F}));
    EXPECT_TRUE(h.asked.addMenus.empty()) << "it was a pan";
    h.drag({.x = 500, .y = 500}, {.x = 500, .y = 500}, PointerButton::Secondary);
    h.askMenu({.x = 500, .y = 500});
    ASSERT_EQ(h.asked.addMenus.size(), 1U);
    EXPECT_EQ(h.asked.addMenus.front().second, std::nullopt);
    h.askMenu(h.title(color));
    EXPECT_EQ(h.asked.nodeMenus.size(), 1U);
    EXPECT_EQ(h.canvas->selection(), std::vector<NodeId>{color}) << "the menu is about this node";
}

TEST(MaterialCanvas, FrameAllFitsEveryNodeAndTheMinimapShowsWhileSomeAreOut) {
    Harness h;
    h.add(NodeKind::Material, {.x = -500, .y = -300});
    h.add(NodeKind::Material, {.x = 2500, .y = 1200});
    EXPECT_TRUE(h.canvas->minimapBounds().has_value());
    EXPECT_TRUE(h.canvas->visibleNodes().empty());
    h.canvas->frameAll();
    EXPECT_EQ(h.canvas->visibleNodes().size(), 2U);
    EXPECT_LT(h.canvas->zoom(), 0.5F);
    EXPECT_EQ(h.canvas->minimapBounds(), std::nullopt);

    h.canvas->setZoom(1.0F);
    const Rect box = h.canvas->minimapBounds().value_or(Rect{});
    ASSERT_GT(box.size.width, 0.0F);
    h.drag(middle(box), {.x = box.left() + 2.0F, .y = box.top() + 2.0F});
    EXPECT_LT(h.canvas->middle().x, 0.0F) << "its top left corner is the first node's";
    h.canvas->setShowsMinimap(false);
    EXPECT_EQ(h.canvas->minimapBounds(), std::nullopt);
}

TEST(MaterialCanvas, PreviewsFillTheirPlaceInEachNodeAndCanBeHidden) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 20, .y = 20});
    h.add(NodeKind::Color, {.x = 5000, .y = 20});
    h.canvas->setPreviews([](NodeId id) { return std::optional{SurfaceId{.value = 100 + id}}; });
    const std::vector<DrawSurface> drawn = surfacesOf(h.painted());
    ASSERT_EQ(drawn.size(), 1U) << "only nodes in view are drawn";
    EXPECT_EQ(drawn.front().surface, SurfaceId{.value = 100 + color});
    const float tall = nodeSize(NodeKind::Color, true).height;
    EXPECT_GT(tall, nodeSize(NodeKind::Color, false).height + 100.0F);
    h.canvas->setShowsPreviews(false);
    EXPECT_TRUE(surfacesOf(h.painted()).empty());
}

TEST(MaterialCanvas, FilesDroppedOnAnImageNodeAreForIt) {
    Harness h;
    const NodeId image = h.add(NodeKind::Image, {.x = 20, .y = 20});
    const NodeId color = h.add(NodeKind::Color, {.x = 400, .y = 20});
    const auto drop = [&](Point at) {
        static_cast<void>(h.router.route(
            coil::core::DropFiles{.window = kWindow, .position = at, .paths = {"a.png"}}));
    };
    drop(h.title(image));
    drop(h.title(color));
    drop({.x = 900, .y = 700});
    EXPECT_EQ(h.asked.dropsOnto,
              (std::vector<std::optional<NodeId>>{image, std::nullopt, std::nullopt}));
}

TEST(MaterialCanvas, DeletingANodeWhileDraggingItIsHarmless) {
    Harness h;
    const NodeId color = h.add(NodeKind::Color, {.x = 20, .y = 20});
    h.press(h.slider(color, 0, 0.5F));
    h.canvas->deleteSelection();
    h.move({.x = 300, .y = 300});
    h.release({.x = 300, .y = 300});
    EXPECT_TRUE(h.document.graph().nodes().empty());
    EXPECT_TRUE(h.document.undo());
    EXPECT_EQ(h.document.graph().nodes().size(), 1U);
}

} // namespace
