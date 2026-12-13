#include "node_graph.hpp"

#include <coil/foundation/assert.hpp>
#include <coil/foundation/geometry.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace viewport_demo {

namespace {

using coil::foundation::Point;

constexpr std::array<std::string_view, 1> kValue{"value"};
constexpr std::array<std::string_view, 2> kOperands{"a", "b"};
constexpr std::array<std::string_view, 1> kSum{"sum"};

/// Segments of the polyline a wire is measured along.
constexpr int kWireSegments = 48;
/// The least horizontal reach of a wire's control points.
constexpr float kMinWireReach = 40.0F;

[[nodiscard]] Point bezier(Point p0, Point p1, Point p2, Point p3, float t) noexcept {
    const float u = 1.0F - t;
    const float a = u * u * u;
    const float b = 3.0F * u * u * t;
    const float c = 3.0F * u * t * t;
    const float d = t * t * t;
    return Point{.x = (a * p0.x) + (b * p1.x) + (c * p2.x) + (d * p3.x),
                 .y = (a * p0.y) + (b * p1.y) + (c * p2.y) + (d * p3.y)};
}

[[nodiscard]] float distance(Point a, Point b) noexcept {
    return std::hypot(b.x - a.x, b.y - a.y);
}

} // namespace

NodeSpec nodeSpec(NodeKind kind) noexcept {
    switch (kind) {
    case NodeKind::Source:
        return NodeSpec{.title = "Source", .inlets = {}, .outlets = kValue};
    case NodeKind::Add:
        return NodeSpec{.title = "Add", .inlets = kOperands, .outlets = kSum};
    case NodeKind::Result:
        return NodeSpec{.title = "Result", .inlets = kValue, .outlets = {}};
    }
    return NodeSpec{};
}

NodeId NodeGraph::add(NodeKind kind, Point position) {
    const NodeId id = m_next++;
    m_nodes.push_back(Node{.id = id, .kind = kind, .position = position});
    return id;
}

const Node* NodeGraph::find(NodeId id) const noexcept {
    const auto found = std::ranges::find(m_nodes, id, &Node::id);
    return found == m_nodes.end() ? nullptr : &*found;
}

bool NodeGraph::move(NodeId id, Point position) {
    const auto found = std::ranges::find(m_nodes, id, &Node::id);
    if (found == m_nodes.end()) {
        return false;
    }
    found->position = position;
    return true;
}

void NodeGraph::raise(NodeId id) {
    const auto found = std::ranges::find(m_nodes, id, &Node::id);
    if (found != m_nodes.end()) {
        std::rotate(found, std::next(found), m_nodes.end());
    }
}

bool NodeGraph::remove(NodeId id) {
    const auto found = std::ranges::find(m_nodes, id, &Node::id);
    if (found == m_nodes.end()) {
        return false;
    }
    m_nodes.erase(found);
    static_cast<void>(disconnectAll(id));
    return true;
}

std::vector<Link> NodeGraph::disconnectAll(NodeId id) {
    std::vector<Link> removed;
    std::erase_if(m_links, [id, &removed](const Link& link) {
        if (link.from.node != id && link.to.node != id) {
            return false;
        }
        removed.push_back(link);
        return true;
    });
    return removed;
}

Connection NodeGraph::connect(PortRef outlet, PortRef inlet) {
    const Node* source = find(outlet.node);
    const Node* target = find(inlet.node);
    if (source == nullptr || target == nullptr ||
        outlet.port >= nodeSpec(source->kind).outlets.size() ||
        inlet.port >= nodeSpec(target->kind).inlets.size()) {
        return Connection::BadPort;
    }
    if (outlet.node == inlet.node) {
        return Connection::SameNode;
    }
    const Link link{.from = outlet, .to = inlet};
    const auto existing = std::ranges::find(m_links, inlet, &Link::to);
    if (existing != m_links.end() && *existing == link) {
        return Connection::Exists;
    }
    // A link source -> target closes a loop if target already reaches source.
    if (reaches(inlet.node, outlet.node)) {
        return Connection::Cycle;
    }
    if (existing != m_links.end()) {
        *existing = link;
        return Connection::Replaced;
    }
    m_links.push_back(link);
    return Connection::Made;
}

std::optional<Link> NodeGraph::disconnect(PortRef inlet) {
    const auto found = std::ranges::find(m_links, inlet, &Link::to);
    if (found == m_links.end()) {
        return std::nullopt;
    }
    const Link link = *found;
    m_links.erase(found);
    return link;
}

std::optional<Link> NodeGraph::linkInto(PortRef inlet) const {
    const auto found = std::ranges::find(m_links, inlet, &Link::to);
    return found == m_links.end() ? std::nullopt : std::optional<Link>{*found};
}

bool NodeGraph::feeds(PortRef outlet) const {
    return std::ranges::contains(m_links, outlet, &Link::from);
}

bool NodeGraph::reaches(NodeId from, NodeId to) const {
    std::vector<NodeId> pending{from};
    std::vector<NodeId> seen;
    while (!pending.empty()) {
        const NodeId at = pending.back();
        pending.pop_back();
        if (at == to) {
            return true;
        }
        if (std::ranges::contains(seen, at)) {
            continue;
        }
        seen.push_back(at);
        for (const Link& link : m_links) {
            if (link.from.node == at) {
                pending.push_back(link.to.node);
            }
        }
    }
    return false;
}

coil::foundation::Size nodeSize(NodeKind kind) noexcept {
    const NodeSpec spec = nodeSpec(kind);
    const std::size_t rows = std::max(spec.inlets.size(), spec.outlets.size());
    return coil::foundation::Size{.width = kNodeWidth,
                                  .height = kNodeHeader + (static_cast<float>(rows) * kPortRow) +
                                            kNodeBottomPadding};
}

coil::foundation::Rect nodeRect(const Node& node, Point origin) noexcept {
    return coil::foundation::Rect{
        .origin = {.x = origin.x + node.position.x, .y = origin.y + node.position.y},
        .size = nodeSize(node.kind)};
}

Point inletPoint(const Node& node, std::size_t index, Point origin) noexcept {
    const coil::foundation::Rect rect = nodeRect(node, origin);
    return Point{.x = rect.left(),
                 .y = rect.top() + kNodeHeader + ((static_cast<float>(index) + 0.5F) * kPortRow)};
}

Point outletPoint(const Node& node, std::size_t index, Point origin) noexcept {
    const coil::foundation::Rect rect = nodeRect(node, origin);
    return Point{.x = rect.right(),
                 .y = rect.top() + kNodeHeader + ((static_cast<float>(index) + 0.5F) * kPortRow)};
}

std::vector<Point> wirePoints(Point from, Point to, float spacing) {
    COIL_EXPECTS(spacing > 0.0F);
    const float reach = std::max(kMinWireReach, std::abs(to.x - from.x) * 0.5F);
    const Point c1{.x = from.x + reach, .y = from.y};
    const Point c2{.x = to.x - reach, .y = to.y};
    std::vector<Point> points{from};
    Point previous = from;
    float carried = 0.0F; // Length walked since the last point emitted.
    for (int segment = 1; segment <= kWireSegments; ++segment) {
        const Point next = bezier(from, c1, c2, to,
                                  static_cast<float>(segment) / static_cast<float>(kWireSegments));
        const float length = distance(previous, next);
        float along = spacing - carried; // Where the next point falls on this segment.
        while (along <= length) {
            const float t = along / length;
            points.push_back(Point{.x = previous.x + ((next.x - previous.x) * t),
                                   .y = previous.y + ((next.y - previous.y) * t)});
            along += spacing;
        }
        carried = length - (along - spacing);
        previous = next;
    }
    if (distance(points.back(), to) > 0.0F) {
        points.push_back(to);
    }
    return points;
}

std::string nodeName(const Node& node) {
    return std::format("{} #{}", nodeSpec(node.kind).title, node.id);
}

} // namespace viewport_demo
