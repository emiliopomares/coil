#include "node_canvas.hpp"

#include "node_graph.hpp"

#include <coil/core/ui_context.hpp>
#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>
#include <coil/platform/window_system.hpp>
#include <coil/render/color.hpp>
#include <coil/render/text.hpp>
#include <coil/render/text_shaper.hpp>
#include <coil/widgets/graph_canvas.hpp>

#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace viewport_demo {

namespace {

using coil::foundation::Point;
using coil::foundation::Rect;
using coil::render::Color;
using coil::widgets::GraphEdit;
using coil::widgets::GraphMove;
using coil::widgets::GraphNode;
using coil::widgets::GraphPin;
using coil::widgets::GraphPort;

[[nodiscard]] Color headerColor(NodeKind kind) noexcept {
    switch (kind) {
    case NodeKind::Source:
        return Color::fromHex(0x2E7D32FFU);
    case NodeKind::Add:
        return Color::fromHex(0x1565C0FFU);
    case NodeKind::Result:
        break;
    }
    return Color::fromHex(0x6A1B9AFFU);
}

[[nodiscard]] std::vector<GraphPin> pins(std::span<const std::string_view> labels) {
    std::vector<GraphPin> made;
    made.reserve(labels.size());
    for (const std::string_view label : labels) {
        made.push_back({.label = std::string{label}});
    }
    return made;
}

[[nodiscard]] GraphNode shown(const Node& node) {
    const NodeSpec spec = nodeSpec(node.kind);
    return GraphNode{.id = node.id,
                     .position = node.position,
                     .width = kNodeWidth,
                     .title = std::string{spec.title},
                     .header = headerColor(node.kind),
                     .inlets = pins(spec.inlets),
                     .outlets = pins(spec.outlets)};
}

[[nodiscard]] coil::widgets::GraphCanvasStyle canvasStyle(coil::render::FontId font,
                                                          float fontSize) {
    coil::widgets::GraphCanvasStyle style;
    style.text = {.font = font, .size = fontSize, .color = Color::fromHex(0xB4B4C0FFU)};
    style.rowHeight = kPortRow;
    return style;
}

/// "Source #1, Add #2"
[[nodiscard]] std::string names(const NodeGraph& graph, const std::vector<NodeId>& ids) {
    std::string text;
    for (const NodeId id : ids) {
        if (const Node* node = graph.find(id)) {
            text += text.empty() ? nodeName(*node) : ", " + nodeName(*node);
        }
    }
    return text;
}

[[nodiscard]] std::string_view nth(std::span<const std::string_view> names, std::size_t index) {
    COIL_EXPECTS(index < names.size());
    return *std::next(names.begin(), static_cast<std::ptrdiff_t>(index));
}

/// "Add #2.sum"
[[nodiscard]] std::string outletName(const Node& node, std::size_t port) {
    return std::format("{}.{}", nodeName(node), nth(nodeSpec(node.kind).outlets, port));
}

/// "Add #2.a"
[[nodiscard]] std::string inletName(const Node& node, std::size_t port) {
    return std::format("{}.{}", nodeName(node), nth(nodeSpec(node.kind).inlets, port));
}

} // namespace

NodeCanvas::NodeCanvas(coil::core::UiContext& context, const coil::render::TextShaper& shaper,
                       coil::render::FontId font, float fontSize, GraphReport report)
    : GraphCanvas(context, shaper, canvasStyle(font, fontSize))
    , m_report{std::move(report)} {}

void NodeCanvas::refresh() {
    coil::widgets::Graph graph;
    graph.nodes.reserve(m_nodes.nodes().size());
    for (const Node& node : m_nodes.nodes()) {
        graph.nodes.push_back(shown(node));
    }
    graph.links.reserve(m_nodes.links().size());
    for (const Link& link : m_nodes.links()) {
        graph.links.push_back(
            {.outlet = {.node = link.from.node, .index = link.from.port, .isOutlet = true},
             .inlet = {.node = link.to.node, .index = link.to.port, .isOutlet = false}});
    }
    setGraph(std::move(graph));
}

void NodeCanvas::report(std::string line) const {
    if (m_report) {
        m_report(std::move(line));
    }
}

bool NodeCanvas::accepts(Point position) const {
    const Rect area = contentBounds();
    return position.x >= area.left() && position.y >= area.top() && position.x < area.right() &&
           position.y < area.bottom();
}

Node NodeCanvas::centredAt(NodeKind kind, Point position) const {
    Node node{.id = 0, .kind = kind, .position = {}};
    const coil::foundation::Size size = nodeSize(shown(node));
    const Point at = view().toCanvas(position);
    node.position = Point{.x = std::round(at.x - (size.width / 2.0F)),
                          .y = std::round(at.y - (size.height / 2.0F))};
    return node;
}

void NodeCanvas::previewDrop(NodeKind kind, Point position) {
    setGhost(accepts(position) ? std::optional{shown(centredAt(kind, position))} : std::nullopt);
}

void NodeCanvas::endPreview() {
    setGhost(std::nullopt);
}

std::optional<NodeId> NodeCanvas::drop(NodeKind kind, Point position) {
    endPreview();
    if (!accepts(position)) {
        return std::nullopt;
    }
    const Point corner = centredAt(kind, position).position;
    const NodeId id = m_nodes.add(kind, corner);
    refresh();
    report(std::format("node added: {} at ({:.0f}, {:.0f})", nodeName(*m_nodes.find(id)), corner.x,
                       corner.y));
    return id;
}

void NodeCanvas::setOnContextMenu(std::function<void(const CanvasMenuTarget&)> onContextMenu) {
    m_onContextMenu = std::move(onContextMenu);
}

bool NodeCanvas::openMenu(coil::platform::WindowId window, Point at, std::optional<NodeId> node) {
    if (!m_onContextMenu) {
        return false;
    }
    m_onContextMenu({.node = node, .window = window, .position = at});
    return true;
}

void NodeCanvas::selectionChanged() {
    if (!m_isQuiet) {
        report(selection().empty() ? std::string{"selection cleared"}
                                   : std::format("selected: {}", names(m_nodes, selection())));
    }
}

std::size_t NodeCanvas::deleteSelection() {
    if (selection().empty()) {
        return 0;
    }
    const std::string removed = names(m_nodes, selection());
    std::size_t count = 0;
    for (const NodeId id : selection()) {
        if (m_nodes.remove(id)) {
            ++count;
        }
    }
    m_isQuiet = true;
    refresh();
    m_isQuiet = false;
    report(std::format("deleted: {}", removed));
    return count;
}

std::size_t NodeCanvas::duplicateSelection() {
    std::vector<NodeId> copies;
    std::string pairs;
    for (const NodeId id : selection()) {
        const Node* original = m_nodes.find(id);
        if (original == nullptr) {
            continue;
        }
        const Node source = *original; // add() may move the nodes.
        const NodeId copy =
            m_nodes.add(source.kind, Point{.x = source.position.x + kDuplicateOffset.x,
                                           .y = source.position.y + kDuplicateOffset.y});
        copies.push_back(copy);
        pairs += std::format("{}{} as {}", pairs.empty() ? "" : ", ", nodeName(source),
                             nodeName(*m_nodes.find(copy)));
    }
    if (copies.empty()) {
        return 0;
    }
    const std::size_t count = copies.size();
    refresh();
    m_isQuiet = true;
    select(std::move(copies));
    m_isQuiet = false;
    report(std::format("duplicated: {}", pairs));
    return count;
}

std::size_t NodeCanvas::disconnectSelection() {
    std::size_t count = 0;
    for (const NodeId id : selection()) {
        count += m_nodes.disconnectAll(id).size();
    }
    if (count > 0) {
        report(std::format("links removed: {} from {}", count, names(m_nodes, selection())));
        refresh();
    }
    return count;
}

void NodeCanvas::nodePressed(NodeId id) {
    m_nodes.raise(id);
    refresh();
}

void NodeCanvas::editBegins() {
    const Node* const first = selection().empty() ? nullptr : m_nodes.find(selection().front());
    m_grabbed = first != nullptr ? std::optional{*first} : std::nullopt;
}

void NodeCanvas::editEnds(GraphEdit edit) {
    const std::optional<Node> before = std::exchange(m_grabbed, std::nullopt);
    const Node* const now = before ? m_nodes.find(before->id) : nullptr;
    if (edit != GraphEdit::Move || !before || now == nullptr || now->position == before->position) {
        return;
    }
    if (selection().size() == 1) {
        report(std::format("node moved: {} to ({:.0f}, {:.0f})", nodeName(*now), now->position.x,
                           now->position.y));
    } else {
        report(std::format("nodes moved: {} by ({:.0f}, {:.0f})", selection().size(),
                           now->position.x - before->position.x,
                           now->position.y - before->position.y));
    }
}

void NodeCanvas::moveNodes(std::span<const GraphMove> moves) {
    for (const GraphMove& move : moves) {
        static_cast<void>(m_nodes.move(move.node, move.position));
    }
    refresh();
}

void NodeCanvas::disconnect(GraphPort inlet) {
    const std::optional<Link> link =
        m_nodes.disconnect(PortRef{.node = inlet.node, .port = inlet.index});
    if (!link) {
        return;
    }
    refresh();
    report(std::format("link removed: {} -> {}",
                       outletName(*m_nodes.find(link->from.node), link->from.port),
                       inletName(*m_nodes.find(link->to.node), link->to.port)));
}

void NodeCanvas::connect(GraphPort outlet, GraphPort inlet) {
    const PortRef from{.node = outlet.node, .port = outlet.index};
    const PortRef to{.node = inlet.node, .port = inlet.index};
    const std::optional<Link> previous = m_nodes.linkInto(to);
    const Connection connection = m_nodes.connect(from, to);
    if (connection != Connection::Made && connection != Connection::Replaced &&
        connection != Connection::Cycle) {
        return; // Nothing changed, and nothing worth telling.
    }
    refresh();
    const std::string wire =
        std::format("{} -> {}", outletName(*m_nodes.find(from.node), from.port),
                    inletName(*m_nodes.find(to.node), to.port));
    if (connection == Connection::Cycle) {
        report(std::format("link refused: {} would close a loop", wire));
    } else if (connection == Connection::Replaced && previous.has_value()) {
        report(std::format("link made: {} (replacing {})", wire,
                           outletName(*m_nodes.find(previous->from.node), previous->from.port)));
    } else {
        report(std::format("link made: {}", wire));
    }
}

} // namespace viewport_demo
