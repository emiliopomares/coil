#pragma once

#include "node_graph.hpp"

#include <coil/core/ui_context.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/graph_canvas.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>

namespace viewport_demo {

/// Told one line about each change to the graph, e.g. "node added: Add #2 at (40, 60)".
using GraphReport = std::function<void(std::string)>;

/// Where Duplicate puts the copies, relative to the originals.
inline constexpr coil::foundation::Point kDuplicateOffset{.x = 24.0F, .y = 24.0F};

/// What a context menu request on the canvas landed on: a node (then selected), or the empty
/// canvas.
struct CanvasMenuTarget {
    std::optional<NodeId> node;
    coil::platform::WindowId window;  ///< The window the request came from.
    coil::foundation::Point position; ///< Window DIPs.
};

/// The node editor: a NodeGraph on a coil::widgets::GraphCanvas, which runs the gestures. Nodes are
/// added by dropping palette items on it (previewDrop, drop). A pressed node comes to the top, and
/// a link that would close a loop is refused. UI thread only.
class NodeCanvas final : public coil::widgets::GraphCanvas {
public:
    /// `report` may be empty. Borrows `shaper`, which must outlive the canvas.
    NodeCanvas(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
               coil::render::FontId font, float fontSize, GraphReport report);

    [[nodiscard]] const NodeGraph& nodes() const noexcept { return m_nodes; }

    /// Called for an OpenContextMenu on the canvas, inside its event handling: it must not destroy
    /// the canvas (defer that). Without one, the request goes on to the canvas's ancestors.
    void setOnContextMenu(std::function<void(const CanvasMenuTarget&)> onContextMenu);

    /// Removes the selected nodes and their links; the number removed.
    std::size_t deleteSelection();
    /// Adds a copy of each selected node, kDuplicateOffset away, and selects the copies (links
    /// are not copied); the number added.
    std::size_t duplicateSelection();
    /// Removes every link to or from a selected node; the number removed.
    std::size_t disconnectSelection();

    /// Whether `position` (window DIPs) is on the canvas, where drop() takes a node.
    [[nodiscard]] bool accepts(coil::foundation::Point position) const;

    /// Shows where a node of `kind` dropped at `position` would go, or nothing if the canvas does
    /// not accept it there.
    void previewDrop(NodeKind kind, coil::foundation::Point position);
    /// Hides the preview.
    void endPreview();

    /// Adds a node of `kind` centred on `position` and hides the preview, if the canvas accepts
    /// it there. Also how the canvas's context menu adds nodes.
    std::optional<NodeId> drop(NodeKind kind, coil::foundation::Point position);

protected:
    void editBegins() override;
    void editEnds(coil::widgets::GraphEdit edit) override;
    void moveNodes(std::span<const coil::widgets::GraphMove> moves) override;
    void connect(coil::widgets::GraphPort outlet, coil::widgets::GraphPort inlet) override;
    void disconnect(coil::widgets::GraphPort inlet) override;
    void nodePressed(NodeId id) override;
    void selectionChanged() override;
    [[nodiscard]] bool openMenu(coil::platform::WindowId window, coil::foundation::Point at,
                                std::optional<NodeId> node) override;

private:
    /// Shows m_nodes as they are now.
    void refresh();
    /// A node of `kind` with its middle at `position` (window DIPs), on whole canvas units.
    [[nodiscard]] Node centredAt(NodeKind kind, coil::foundation::Point position) const;
    void report(std::string line) const;

    NodeGraph m_nodes;
    GraphReport m_report;
    std::function<void(const CanvasMenuTarget&)> m_onContextMenu;
    std::optional<Node> m_grabbed; ///< The first node being moved, as it was.
    bool m_isQuiet = false;        ///< A command that says what it did selects nodes.
};

} // namespace viewport_demo
