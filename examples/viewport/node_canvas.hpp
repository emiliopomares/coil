#pragma once

#include "node_graph.hpp"

#include <coil/core/intent.hpp>
#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
#include <coil/platform/input_source.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/painter.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_measure.hpp>
#include <coil/render/text_shaper.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace viewport_demo {

/// Told one line about each change to the graph, e.g. "node added: Add #2 at (40, 60)".
using GraphReport = std::function<void(std::string)>;

/// Room between wire dots, in DIPs.
inline constexpr float kWireSpacing = 1.0F;
/// A wire's thickness, in DIPs.
inline constexpr float kWireWidth = 3.0F;

/// How far the view moves per wheel step, in DIPs.
inline constexpr float kCanvasScrollStep = 40.0F;
/// How far a secondary drag must travel to count as panning rather than a click (which asks for a
/// context menu).
inline constexpr float kPanThreshold = 4.0F;
/// The minimap's size and its distance from the canvas's bottom-right corner, in DIPs.
inline constexpr coil::foundation::Size kMinimapSize{.width = 168.0F, .height = 112.0F};
inline constexpr float kMinimapMargin = 10.0F;
/// Where Duplicate puts the copies, relative to the originals.
inline constexpr coil::foundation::Point kDuplicateOffset{.x = 24.0F, .y = 24.0F};

/// What a context menu request on the canvas landed on: a node (then selected), or the empty
/// canvas.
struct CanvasMenuTarget {
    std::optional<NodeId> node;
    coil::platform::WindowId window;  ///< The window the request came from.
    coil::foundation::Point position; ///< Window DIPs.
};

/// The node editor's canvas: a scrollable view of the graph's wires under its nodes, each node a
/// coloured header with its title over rows of inlets (left) and outlets (right).
///
/// Selection: a primary press on a node selects just it (Shift adds it, or removes it if it was
/// selected); a primary drag on the empty canvas draws a selection rectangle and selects the nodes
/// it touches (Shift adds them); a click on the empty canvas clears the selection. A primary drag
/// on a selected node moves every selected node. A drag from a port to a port of the other side
/// connects them; a drag from a connected inlet picks up its wire.
///
/// View: the wheel scrolls it; a middle or secondary drag pans it. When a node is out of view, a
/// minimap in the bottom-right corner shows every node and the view; a press or drag in it centres
/// the view there. Nodes are added by dropping palette items on it (previewDrop, drop).
///
/// An OpenContextMenu on the canvas (not right after a secondary pan) calls onContextMenu; on an
/// unselected node it first selects just that node. UI thread only.
class NodeCanvas final : public coil::core::Widget {
public:
    /// The texts a node of one kind shows.
    struct KindTexts {
        coil::render::MeasuredText title;
        std::vector<coil::render::MeasuredText> inlets;
        std::vector<coil::render::MeasuredText> outlets;
    };

    /// Measures the texts of every kind; fails as measureText does. `report` may be empty.
    [[nodiscard]] static coil::foundation::Expected<std::unique_ptr<NodeCanvas>>
    create(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
           coil::render::FontId font, float fontSize, GraphReport report);

    NodeCanvas(coil::core::UiContext& context, std::array<KindTexts, kNodeKinds.size()> texts,
               GraphReport report);

    [[nodiscard]] const NodeGraph& graph() const noexcept { return m_graph; }

    /// Called for an OpenContextMenu on the canvas, inside its event handling: it must not destroy
    /// the canvas (defer that). Without one, the request goes on to the canvas's ancestors.
    void setOnContextMenu(std::function<void(const CanvasMenuTarget&)> onContextMenu);

    /// The selected nodes, in ascending id order.
    [[nodiscard]] const std::vector<NodeId>& selection() const noexcept { return m_selection; }

    [[nodiscard]] bool isSelected(NodeId id) const;
    /// Selects every node.
    void selectAll();
    void clearSelection();

    /// Removes the selected nodes and their links; the number removed.
    std::size_t deleteSelection();
    /// Adds a copy of each selected node, kDuplicateOffset away, and selects the copies (links
    /// are not copied); the number added.
    std::size_t duplicateSelection();
    /// Removes every link to or from a selected node; the number removed.
    std::size_t disconnectSelection();

    /// The canvas point (DIPs) at the view's top-left corner.
    [[nodiscard]] coil::foundation::Point scrollOffset() const noexcept { return m_scroll; }

    void setScrollOffset(coil::foundation::Point offset);
    /// Scrolls so that the nodes' bounding box is centred in the view (the canvas origin if there
    /// are none).
    void frameAll();

    /// The minimap's rectangle (window DIPs), while some node is out of view.
    [[nodiscard]] std::optional<coil::foundation::Rect> minimapBounds() const;
    /// The view's rectangle inside the minimap, while it is shown.
    [[nodiscard]] std::optional<coil::foundation::Rect> minimapViewBounds() const;
    /// The selection rectangle being dragged (window DIPs), if any.
    [[nodiscard]] std::optional<coil::foundation::Rect> marqueeBounds() const;

    /// Whether `position` (window DIPs) is on the canvas, where drop() takes a node.
    [[nodiscard]] bool accepts(coil::foundation::Point position) const;

    /// Shows where a node of `kind` dropped at `position` would go, or nothing if the canvas does
    /// not accept it there.
    void previewDrop(NodeKind kind, coil::foundation::Point position);
    /// Hides the preview.
    void endPreview();
    /// The preview's rectangle (window DIPs), if shown.
    [[nodiscard]] std::optional<coil::foundation::Rect> previewBounds() const;

    /// Adds a node of `kind` centred on `position` and hides the preview, if the canvas accepts
    /// it there. Also how the canvas's context menu adds nodes.
    std::optional<NodeId> drop(NodeKind kind, coil::foundation::Point position);

    /// Node `id`'s rectangle and port centres in window DIPs, from the last layout.
    /// Precondition: the graph has node `id`.
    [[nodiscard]] coil::foundation::Rect nodeBounds(NodeId id) const;
    [[nodiscard]] coil::foundation::Point inletAt(NodeId id, std::size_t index) const;
    [[nodiscard]] coil::foundation::Point outletAt(NodeId id, std::size_t index) const;

    /// Whether a wire is being dragged from a port.
    [[nodiscard]] bool wiring() const noexcept { return std::holds_alternative<Wiring>(m_gesture); }

    [[nodiscard]] coil::core::Reply onIntent(const coil::core::RoutedIntent& event) override;

protected:
    /// All the room it is given.
    [[nodiscard]] coil::foundation::Size
    measureContent(const coil::layout::BoxConstraints& constraints) override;
    void paint(coil::render::Painter& painter) const override;

private:
    /// A port of a node: an inlet or an outlet.
    struct Port {
        PortRef ref;
        bool outlet = false;

        friend constexpr bool operator==(Port, Port) = default;
    };

    /// The selected nodes, dragged together.
    struct MovingNodes {
        coil::foundation::Point grab; ///< Where the pointer went down (window DIPs).
        std::vector<Node> start;      ///< Each moving node as it was when grabbed.
    };

    struct Marquee {
        coil::foundation::Point anchor; ///< Where the drag started (window DIPs).
        coil::foundation::Point pointer;
        bool additive = false;       ///< Shift: adds to the selection held at the start.
        std::vector<NodeId> before;  ///< That selection, or none without Shift.
        std::vector<NodeId> pressed; ///< The selection when the drag started.
    };

    struct Panning {
        coil::foundation::Point last; ///< The pointer's last position (window DIPs).
        float travelled = 0.0F;
        coil::platform::PointerButton button = coil::platform::PointerButton::Middle;
    };

    /// How the minimap maps canvas points to its own, fixed while it is dragged so the map does
    /// not shift under the pointer.
    struct MinimapMap {
        coil::foundation::Point world;  ///< The canvas point at the map's top-left corner.
        coil::foundation::Point corner; ///< That corner (window DIPs).
        float scale = 1.0F;
    };

    struct MinimapDrag {
        MinimapMap map;
    };

    struct Wiring {
        Port anchor; ///< Where the wire starts.
        coil::foundation::Point pointer;
        std::optional<Port> target; ///< The port under the pointer it would connect to.
    };

    struct Preview {
        NodeKind kind = NodeKind::Source;
        coil::foundation::Point position; ///< Window DIPs.
    };

    [[nodiscard]] coil::foundation::Point origin() const;
    [[nodiscard]] coil::foundation::Point portPoint(Port port) const;
    /// The topmost port within kPortHitRadius of `position`.
    [[nodiscard]] std::optional<Port> portAt(coil::foundation::Point position) const;
    /// The topmost node under `position`.
    [[nodiscard]] const Node* nodeAt(coil::foundation::Point position) const;
    /// The port under `position` that a wire from `anchor` may connect to.
    [[nodiscard]] std::optional<Port> targetAt(Port anchor, coil::foundation::Point position) const;
    /// The top-left corner (canvas coordinates) of a node of `kind` centred on `position`.
    [[nodiscard]] coil::foundation::Point centredAt(NodeKind kind,
                                                    coil::foundation::Point position) const;

    /// The view's rectangle in canvas coordinates.
    [[nodiscard]] coil::foundation::Rect viewRect() const;
    /// The union of the nodes' rectangles (canvas coordinates), if there are any.
    [[nodiscard]] std::optional<coil::foundation::Rect> nodesRect() const;
    [[nodiscard]] std::optional<MinimapMap> minimapMap() const;
    /// Centres the view on the canvas point under `position` in the minimap `map`.
    void jumpTo(const MinimapMap& map, coil::foundation::Point position);
    /// Selects exactly `nodes`, reporting a change.
    void select(std::vector<NodeId> nodes);

    [[nodiscard]] coil::core::Reply onPointerDown(const coil::core::PointerDown& down);
    [[nodiscard]] coil::core::Reply onPress(coil::foundation::Point position, bool shift);
    [[nodiscard]] coil::core::Reply onContextMenu(const coil::core::OpenContextMenu& request);
    void onMove(coil::foundation::Point position);
    void onRelease();
    void finishMove(const MovingNodes& moving);
    void finishMarquee(const Marquee& marquee);
    void finishWire(const Wiring& wiring);
    void report(std::string line) const;

    void paintGrid(coil::render::Painter& painter) const;
    void paintNode(coil::render::Painter& painter, const Node& node, bool ghost) const;
    void paintMinimap(coil::render::Painter& painter) const;
    void paintPort(coil::render::Painter& painter, Port port, coil::foundation::Point at) const;

    NodeGraph m_graph;
    std::array<KindTexts, kNodeKinds.size()> m_texts;
    GraphReport m_report;
    std::variant<std::monostate, MovingNodes, Wiring, Marquee, Panning, MinimapDrag> m_gesture;
    std::optional<Preview> m_preview;
    std::vector<NodeId> m_selection;
    coil::foundation::Point m_scroll;
    std::function<void(const CanvasMenuTarget&)> m_onContextMenu;
    /// A secondary drag just panned: the OpenContextMenu that follows its release is ignored.
    bool m_skipMenu = false;
};

} // namespace viewport_demo
