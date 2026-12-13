#pragma once

#include <coil/foundation/geometry.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace viewport_demo {

/// The kinds of node the node editor offers.
enum class NodeKind : std::uint8_t { Source, Add, Result };

inline constexpr std::array kNodeKinds{NodeKind::Source, NodeKind::Add, NodeKind::Result};

/// A kind's title and the names of its inlets (left side) and outlets (right side), top to bottom.
struct NodeSpec {
    std::string_view title;
    std::span<const std::string_view> inlets;
    std::span<const std::string_view> outlets;
};

/// Source: one outlet. Add: two inlets, one outlet. Result: one inlet.
[[nodiscard]] NodeSpec nodeSpec(NodeKind kind) noexcept;

using NodeId = std::uint32_t;

/// A node: its kind and its top-left corner in canvas coordinates (DIPs).
struct Node {
    NodeId id = 0;
    NodeKind kind = NodeKind::Source;
    coil::foundation::Point position;
};

/// One inlet or outlet of a node, by index on its side.
struct PortRef {
    NodeId node = 0;
    std::size_t port = 0;

    friend constexpr bool operator==(PortRef, PortRef) = default;
};

/// A wire from an outlet to an inlet.
struct Link {
    PortRef from; ///< An outlet.
    PortRef to;   ///< An inlet.

    friend constexpr bool operator==(Link, Link) = default;
};

/// What connect() did.
enum class Connection : std::uint8_t {
    Made,     ///< A new link.
    Replaced, ///< A new link, in place of the one the inlet had.
    Exists,   ///< That very link was already there; nothing changed.
    SameNode, ///< Refused: an outlet cannot feed its own node.
    Cycle,    ///< Refused: the link would close a loop.
    BadPort,  ///< Refused: no such node, outlet or inlet.
};

/// The node editor's graph: nodes in drawing order (last on top) and the links between them. Each
/// inlet takes at most one link; an outlet may feed any number of inlets. The graph never holds a
/// loop.
class NodeGraph {
public:
    /// Adds a node of `kind` at `position` on top of the others; ids start at 1 and are never
    /// reused.
    [[nodiscard]] NodeId add(NodeKind kind, coil::foundation::Point position);

    [[nodiscard]] const Node* find(NodeId id) const noexcept;

    /// Moves node `id` to `position`; false if there is no such node.
    [[nodiscard]] bool move(NodeId id, coil::foundation::Point position);

    /// Puts node `id` on top of the others, if there is such a node.
    void raise(NodeId id);

    /// Removes node `id` and every link to or from it; false if there is no such node.
    [[nodiscard]] bool remove(NodeId id);

    /// Removes every link to or from node `id` and returns them, in link order.
    std::vector<Link> disconnectAll(NodeId id);

    /// Links `outlet` to `inlet`, unless refused (see Connection).
    [[nodiscard]] Connection connect(PortRef outlet, PortRef inlet);

    /// Removes the link into `inlet` and returns it, if there is one.
    std::optional<Link> disconnect(PortRef inlet);

    /// The link into `inlet`, if any.
    [[nodiscard]] std::optional<Link> linkInto(PortRef inlet) const;

    /// Whether `outlet` feeds any inlet.
    [[nodiscard]] bool feeds(PortRef outlet) const;

    [[nodiscard]] std::span<const Node> nodes() const noexcept { return m_nodes; }

    [[nodiscard]] std::span<const Link> links() const noexcept { return m_links; }

private:
    [[nodiscard]] bool reaches(NodeId from, NodeId to) const;

    std::vector<Node> m_nodes;
    std::vector<Link> m_links;
    NodeId m_next = 1;
};

/// Node geometry, in DIPs.
inline constexpr float kNodeWidth = 150.0F;
inline constexpr float kNodeHeader = 26.0F;
inline constexpr float kPortRow = 24.0F;
inline constexpr float kNodeBottomPadding = 8.0F;
inline constexpr float kPortRadius = 6.0F;
/// How far from a port's centre a press or release still counts as on it.
inline constexpr float kPortHitRadius = 10.0F;

/// The size of a node of `kind`: one row per inlet or outlet, whichever side has more.
[[nodiscard]] coil::foundation::Size nodeSize(NodeKind kind) noexcept;

/// `node`'s rectangle, offset by `origin` (the canvas's top-left corner).
[[nodiscard]] coil::foundation::Rect nodeRect(const Node& node,
                                              coil::foundation::Point origin = {}) noexcept;

/// The centre of inlet `index` (on the left edge) and outlet `index` (on the right edge) of
/// `node`, offset by `origin`.
[[nodiscard]] coil::foundation::Point inletPoint(const Node& node, std::size_t index,
                                                 coil::foundation::Point origin = {}) noexcept;
[[nodiscard]] coil::foundation::Point outletPoint(const Node& node, std::size_t index,
                                                  coil::foundation::Point origin = {}) noexcept;

/// The wire from an outlet at `from` to an inlet at `to`: the control points of a cubic bezier
/// (from, two handles, to) leaving `from` to the right and entering `to` from the left. The handles
/// reach half the horizontal distance, and at least 40 DIPs.
[[nodiscard]] std::array<coil::foundation::Point, 4> wireCurve(coil::foundation::Point from,
                                                               coil::foundation::Point to) noexcept;

/// "Add #2".
[[nodiscard]] std::string nodeName(const Node& node);

} // namespace viewport_demo
