#pragma once

#include <coil/core/automation.hpp>
#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/label.hpp>
#include <coil/widgets/text_cache.hpp>

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace coil::widgets {

using GraphNodeId = std::uint32_t;

/// One end of a wire: outlet or inlet `index` of a node.
struct GraphPort {
    GraphNodeId node = 0;
    std::size_t index = 0;
    bool isOutlet = false;

    friend constexpr auto operator<=>(GraphPort, GraphPort) = default;
};

/// Which edge of a node a port sits on. `Auto` places inlets on the left and outlets on the right.
enum class GraphPinSide : std::uint8_t { Auto, Left, Right, Top, Bottom };

/// How a port looks.
struct GraphPin {
    std::string label;
    render::Color color = render::Color::fromRgba8(0x8A, 0xB4, 0xF8);
    GraphPinSide side = GraphPinSide::Auto;

    friend bool operator==(const GraphPin&, const GraphPin&) = default;
};

/// What a GraphCanvas shows of a node: a coloured header, a row for each port (inlets on the left
/// edge, outlets on the right), and room under them for what the application draws.
struct GraphNode {
    GraphNodeId id = 0;
    foundation::Point position; ///< Its top-left corner, in canvas units.
    float width = 160.0F;
    std::string title;
    render::Color header = render::Color::fromRgba8(0x15, 0x65, 0xC0);
    std::vector<GraphPin> inlets;
    std::vector<GraphPin> outlets;
    float bodyHeight = 0.0F;

    friend bool operator==(const GraphNode&, const GraphNode&) = default;
};

/// A wire from an outlet to an inlet.
struct GraphLink {
    GraphPort outlet;
    GraphPort inlet;

    friend constexpr bool operator==(GraphLink, GraphLink) = default;
};

/// Nodes in drawing order (the last is on top) and the wires between them.
struct Graph {
    std::vector<GraphNode> nodes;
    std::vector<GraphLink> links;
};

struct GraphMove {
    GraphNodeId node = 0;
    foundation::Point position;
};

/// What the user did with one drag.
enum class GraphEdit : std::uint8_t { Move, Connect, Disconnect };

/// How canvas units map to the window: `corner` (window DIPs) shows the canvas point `scroll`, and
/// one unit is `zoom` DIPs.
struct GraphView {
    foundation::Point corner;
    foundation::Point scroll;
    float zoom = 1.0F;

    [[nodiscard]] foundation::Point toWindow(foundation::Point canvas) const noexcept;
    [[nodiscard]] foundation::Rect toWindow(foundation::Rect canvas) const noexcept;
    [[nodiscard]] foundation::Point toCanvas(foundation::Point window) const noexcept;
};

/// A wire from an outlet to an inlet: the control points of a cubic bezier that leaves to the
/// right and arrives from the left. The handles reach half the horizontal distance, and at least
/// 40 units.
[[nodiscard]] std::array<foundation::Point, 4> wireCurve(foundation::Point from,
                                                         foundation::Point to) noexcept;

/// A wire whose endpoints leave `fromSide` and arrive at `toSide` (Top/Bottom/Left/Right).
[[nodiscard]] std::array<foundation::Point, 4> wireCurve(foundation::Point from,
                                                         foundation::Point to,
                                                         GraphPinSide fromSide,
                                                         GraphPinSide toSide) noexcept;

/// Sizes are in canvas units, i.e. DIPs at zoom 1, unless they say otherwise.
struct GraphCanvasStyle {
    TextStyle text; ///< Of the port labels; its colour too.
    render::Color title = render::Color::fromRgba8(0xF2, 0xF2, 0xF5);
    render::Color background = render::Color::fromRgba8(0x15, 0x15, 0x1A);
    render::Color grid = render::Color::fromRgba8(0x1D, 0x1D, 0x24);
    render::Color node = render::Color::fromRgba8(0x2A, 0x2A, 0x33);
    render::Color border = render::Color::fromRgba8(0x4A, 0x4A, 0x56);
    render::Color selected = render::Color::fromRgba8(0x4C, 0x9A, 0xFF);
    render::Color freePort = render::Color::fromRgba8(0x1B, 0x1B, 0x21); ///< Inside free ports.
    render::Color pendingWire = render::Color::fromRgba8(0xF2, 0xC2, 0x30);
    render::Color target = render::Color::fromRgba8(0x66, 0xBB, 0x6A); ///< Where it may go.
    render::Color minimap = render::Color::fromRgba8(0x1A, 0x1A, 0x20, 0xE6);
    render::Color minimapView = render::Color::fromRgba8(0xE8, 0xE8, 0xEC);
    float headerHeight = 26.0F;
    float rowHeight = 22.0F;
    float padding = 12.0F;      ///< Beside texts.
    float bottomPadding = 8.0F; ///< Under the ports and the body.
    float cornerRadius = 6.0F;
    float portRadius = 6.0F;
    float wireWidth = 3.0F;
    float gridStep = 24.0F;
    /// In window DIPs, as is its distance from the canvas's bottom-right corner.
    foundation::Size minimapSize{.width = 168.0F, .height = 112.0F};
    float minimapMargin = 10.0F;
};

/// A graph of nodes joined by wires, for editors of materials, scripts and the like. The canvas
/// draws a copy of the graph and runs the gestures; the application keeps the graph, and derives
/// from this class to be told of every edit. After each change it calls setGraph again. Drags are
/// live: the hooks below are called as the pointer moves, between editBegins and editEnds, so that
/// a drag can be one undo step.
///
/// Editing: a drag from a port to one of the other side connects them, and one from a connected
/// inlet picks its wire up. A click selects a node, and with Shift adds it or takes it away; a drag
/// on the empty canvas selects what it touches; a drag on a selected node moves the selection.
///
/// View: the wheel zooms around the pointer; a middle or secondary drag pans. While a node is out
/// of view a minimap shows them all; a press or drag in it moves the view.
///
/// Hooks run inside event handling: they must not destroy the canvas (defer that). Automation:
/// role Panel. UI thread only. Borrows the shaper, which must outlive it.
class GraphCanvas : public core::Widget {
public:
    static constexpr float kMinZoom = 0.25F;
    static constexpr float kMaxZoom = 2.0F;

    /// Shows `graph` from now on. Nodes that are gone leave the selection; links of ports that do
    /// not exist are not drawn. Precondition: ids are unique.
    void setGraph(Graph graph);

    [[nodiscard]] const Graph& graph() const noexcept { return m_graph; }

    /// In ascending order.
    [[nodiscard]] const std::vector<GraphNodeId>& selection() const noexcept { return m_selection; }

    [[nodiscard]] bool isSelected(GraphNodeId id) const;
    /// Selects exactly `nodes`; those that do not exist are left out.
    void select(std::vector<GraphNodeId> nodes);
    void selectAll();
    void clearSelection();

    [[nodiscard]] float zoom() const noexcept { return m_zoom; }

    /// Zooms to `zoom` (limited), keeping the canvas point in the middle of the view.
    void setZoom(float zoom);

    /// The canvas point at the view's top-left corner.
    [[nodiscard]] foundation::Point scrollOffset() const noexcept { return m_scroll; }

    void setScrollOffset(foundation::Point offset);

    /// Moves the view so that the canvas point is in its middle.
    void centreOn(foundation::Point canvas);

    /// Centres every node in the view, zoomed out if needed to fit, but not in. Nothing without
    /// nodes or before the first layout.
    void frameAll();

    /// The mapping from canvas units to the window, from the last layout.
    [[nodiscard]] GraphView view() const noexcept;

    /// The canvas point in the middle of the view.
    [[nodiscard]] foundation::Point middle() const noexcept;

    [[nodiscard]] bool showsMinimap() const noexcept { return m_showMinimap; }

    /// Whether the minimap may show, i.e. does while a node is out of view. Initially true.
    void setShowsMinimap(bool shown);

    /// The minimap and the view's rectangle in it (window DIPs), while shown.
    [[nodiscard]] std::optional<foundation::Rect> minimapBounds() const;
    [[nodiscard]] std::optional<foundation::Rect> minimapViewBounds() const;

    /// The rectangle being dragged to select nodes (window DIPs), if any.
    [[nodiscard]] std::optional<foundation::Rect> marqueeBounds() const;

    /// Whether a wire is being dragged.
    [[nodiscard]] bool isWiring() const noexcept {
        return std::holds_alternative<Wiring>(m_gesture);
    }

    /// The size `node` is drawn with at zoom 1.
    [[nodiscard]] foundation::Size nodeSize(const GraphNode& node) const noexcept;

    /// Node `id` in window DIPs, its body, and the centre of one of its ports; none if it does not
    /// exist.
    [[nodiscard]] std::optional<foundation::Rect> nodeBounds(GraphNodeId id) const;
    [[nodiscard]] std::optional<foundation::Rect> bodyBounds(GraphNodeId id) const;
    [[nodiscard]] std::optional<foundation::Point> portPoint(GraphPort port) const;

    /// The topmost node at `window` (window DIPs).
    [[nodiscard]] std::optional<GraphNodeId> nodeAt(foundation::Point window) const;

    /// The nodes at least partly in view, in drawing order.
    [[nodiscard]] std::vector<GraphNodeId> visibleNodes() const;

    /// Shows a node that is not there yet, faded and on top: what a drop would add. None: nothing.
    void setGhost(std::optional<GraphNode> ghost);

    [[nodiscard]] const std::optional<GraphNode>& ghost() const noexcept { return m_ghost; }

    [[nodiscard]] core::Reply onIntent(const core::RoutedIntent& event) override;

    [[nodiscard]] std::optional<platform::CursorShape>
    cursor(foundation::Point position) const override;

protected:
    /// What bodyPressed did.
    enum class BodyPress : std::uint8_t {
        Ignored, ///< The press is for the node, which is selected and may be moved.
        Handled,
        Dragged, ///< bodyDragged and bodyReleased follow.
    };

    GraphCanvas(core::UiContext& context, const render::TextShaper& shaper, GraphCanvasStyle style);

    [[nodiscard]] const GraphCanvasStyle& style() const noexcept { return m_style; }

    /// Writes one line in `row` (window DIPs) at the canvas's zoom, cut with an ellipsis if it is
    /// too long; `align` from 0 (left) to 1 (right). Nothing while it would be too small to read.
    void paintText(render::Painter& painter, std::string_view text, foundation::Rect row,
                   float align, render::Color color) const;

    // ---- Edits: the application changes its graph and calls setGraph ----

    /// A drag that may edit the graph starts, and ends. Moves nothing if it was only a click.
    virtual void editBegins() {}

    virtual void editEnds(GraphEdit /*edit*/) {}

    virtual void moveNodes(std::span<const GraphMove> moves) = 0;
    /// Whether a wire may be dropped there: by default, unless both are on one node.
    [[nodiscard]] virtual bool canConnect(GraphPort outlet, GraphPort inlet) const;
    virtual void connect(GraphPort outlet, GraphPort inlet) = 0;
    /// The wire into `inlet` was picked up.
    virtual void disconnect(GraphPort inlet) = 0;

    // ---- Told ----

    /// A node was pressed, and is selected: e.g. to put it on top.
    virtual void nodePressed(GraphNodeId /*id*/) {}

    /// The selection is another one; for a drag, once it ends.
    virtual void selectionChanged() {}

    /// What a status line may show changed: scroll, zoom, or the selection, also during a drag.
    virtual void viewChanged() {}

    // ---- Asked for ----

    /// A menu at `at` (window DIPs): about the selection, which holds `node`, or the empty canvas.
    /// False if there is none, so that others may offer theirs.
    [[nodiscard]] virtual bool openMenu(platform::WindowId window, foundation::Point at,
                                        std::optional<GraphNodeId> node);

    /// A new wire from `port` was dropped on the empty canvas at `at` (window DIPs).
    virtual void wireDropped(platform::WindowId /*window*/, foundation::Point /*at*/,
                             GraphPort /*port*/) {}

    /// Files were dropped at `at` (canvas units), on `node` if there is one. False: not taken.
    [[nodiscard]] virtual bool filesDropped(const std::vector<std::string>& paths,
                                            foundation::Point at, std::optional<GraphNodeId> node);

    // ---- The body of a node ----

    /// Draws a node's body, which is at `body` (window DIPs). Only for nodes in view.
    virtual void paintBody(render::Painter& /*painter*/, GraphNodeId /*id*/,
                           foundation::Rect /*body*/) const {}

    /// A primary press on a body, at `at` (window DIPs), and what follows it.
    [[nodiscard]] virtual BodyPress bodyPressed(GraphNodeId id, foundation::Point at);

    /// The node may be gone by now.
    virtual void bodyDragged(GraphNodeId /*id*/, foundation::Point /*at*/) {}

    virtual void bodyReleased(GraphNodeId /*id*/) {}

    [[nodiscard]] virtual std::optional<platform::CursorShape>
    bodyCursor(GraphNodeId id, foundation::Point at) const;

    /// All the room there is.
    [[nodiscard]] foundation::Size
    measureContent(const layout::BoxConstraints& constraints) override;
    void paint(render::Painter& painter) const override;
    [[nodiscard]] core::AutomationInfo automationInfo() const override;

private:
    struct Moving {
        foundation::Point grab; ///< Canvas units.
        std::vector<GraphMove> start;
    };

    struct Wiring {
        GraphPort anchor;
        foundation::Point pointer; ///< Window DIPs.
        std::optional<GraphPort> target;
        bool pickedUp = false; ///< It was connected: dropped on nothing, it just goes.
    };

    struct Marquee {
        foundation::Point anchor; ///< Canvas units.
        foundation::Point pointer;
        std::vector<GraphNodeId> kept;    ///< With Shift: what was selected.
        std::vector<GraphNodeId> pressed; ///< The selection when the drag started.
    };

    struct Panning {
        platform::PointerButton button = platform::PointerButton::Middle;
        foundation::Point last; ///< Window DIPs.
        float travelled = 0.0F;
    };

    struct InBody {
        GraphNodeId node = 0;
    };

    /// How the minimap maps canvas units to the window, fixed while it is dragged.
    struct MinimapDrag {
        GraphView map;
    };

    [[nodiscard]] const GraphNode* find(GraphNodeId id) const;
    [[nodiscard]] const GraphPin* pinOf(GraphPort port) const;
    [[nodiscard]] foundation::Rect rectOf(const GraphNode& node) const noexcept;
    [[nodiscard]] foundation::Rect bodyOf(const GraphNode& node) const noexcept;
    /// The port's centre in canvas units.
    [[nodiscard]] foundation::Point pointOf(const GraphNode& node, GraphPort port) const noexcept;
    [[nodiscard]] std::optional<foundation::Rect> graphBounds() const;
    [[nodiscard]] std::optional<GraphPort> portAt(foundation::Point window) const;
    [[nodiscard]] bool mayConnect(GraphPort a, GraphPort b) const;
    [[nodiscard]] GraphView minimapMap() const;
    /// Takes `nodes`, sorted; whether that was a change.
    bool takeSelection(std::vector<GraphNodeId> nodes);
    void viewMoved();

    [[nodiscard]] core::Reply onDown(const core::PointerDown& down);
    [[nodiscard]] core::Reply onPress(foundation::Point window, bool shift);
    [[nodiscard]] core::Reply pressPort(GraphPort port, foundation::Point window);
    [[nodiscard]] core::Reply pressNode(GraphNodeId id, foundation::Point window, bool shift);
    void onMove(foundation::Point window);
    void dragNodes(const Moving& moving, foundation::Point at);
    void dragMarquee(Marquee& marquee, foundation::Point at);
    void onRelease(platform::WindowId windowId, foundation::Point window);
    void dropWire(const Wiring& wiring, platform::WindowId windowId, foundation::Point window);
    void onScroll(const core::Scroll& scroll);
    [[nodiscard]] core::Reply onMenu(const core::OpenContextMenu& request);

    void paintGrid(render::Painter& painter) const;
    void paintWire(render::Painter& painter, foundation::Point from, foundation::Point to,
                   render::Color color, GraphPinSide fromSide = GraphPinSide::Right,
                   GraphPinSide toSide = GraphPinSide::Left) const;
    void paintWires(render::Painter& painter) const;
    void paintPending(render::Painter& painter, const Wiring& wiring) const;
    /// `ghost`: faded, without ports or body.
    void paintNode(render::Painter& painter, const GraphNode& node, bool ghost) const;
    void paintPort(render::Painter& painter, const GraphNode& node, GraphPort port) const;
    void paintMinimap(render::Painter& painter) const;

    const render::TextShaper* m_shaper;
    GraphCanvasStyle m_style;
    Graph m_graph;
    std::map<GraphNodeId, std::size_t> m_places; ///< Of each node in m_graph.nodes.
    std::set<GraphPort> m_wired;                 ///< The ports that have a wire.
    std::optional<GraphNode> m_ghost;
    std::vector<GraphNodeId> m_selection; ///< Ascending.
    std::variant<std::monostate, Moving, Wiring, Marquee, Panning, InBody, MinimapDrag> m_gesture;
    foundation::Point m_scroll;
    float m_zoom = 1.0F;
    bool m_showMinimap = true;
    bool m_skipMenu = false; ///< A secondary drag just panned: no menu on its release.
    /// By font size in half DIPs, made as zoom levels are used.
    mutable std::map<int, TextCache> m_texts;
};

} // namespace coil::widgets
