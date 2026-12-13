#pragma once

#include "node_graph.hpp"

#include <coil/core/routing.hpp>
#include <coil/core/ui_context.hpp>
#include <coil/core/widget.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/layout/box_constraints.hpp>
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

/// The node editor's canvas: the graph's wires under its nodes, each node a coloured header with
/// its title over rows of inlets (left) and outlets (right). A primary drag on a node moves it; a
/// drag from a port to a port of the other side connects them; a drag from a connected inlet picks
/// up its wire. Nodes are added by dropping palette items on it (previewDrop, drop). UI thread
/// only.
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
    /// it there.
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

    struct MovingNode {
        NodeId node = 0;
        coil::foundation::Point grab;  ///< The pointer's offset from the node's corner.
        coil::foundation::Point start; ///< The node's position when grabbed.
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

    [[nodiscard]] coil::core::Reply onPress(coil::foundation::Point position);
    void onMove(coil::foundation::Point position);
    void onRelease();
    void finishWire(const Wiring& wiring);
    void report(std::string line) const;

    void paintGrid(coil::render::Painter& painter) const;
    void paintNode(coil::render::Painter& painter, const Node& node, bool ghost) const;
    void paintPort(coil::render::Painter& painter, Port port, coil::foundation::Point at) const;

    NodeGraph m_graph;
    std::array<KindTexts, kNodeKinds.size()> m_texts;
    GraphReport m_report;
    std::variant<std::monostate, MovingNode, Wiring> m_gesture;
    std::optional<Preview> m_preview;
};

} // namespace viewport_demo
