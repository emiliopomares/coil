#pragma once

#include "texture.hpp"

#include <coil/foundation/geometry.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace material_editor {

/// The kinds of node a material graph is made of.
enum class NodeKind : std::uint8_t {
    Image,       ///< A picture from a PNG file.
    Color,       ///< One colour.
    Checker,     ///< Black and white squares.
    Noise,       ///< Soft random clouds that tile.
    Gradient,    ///< Black to white.
    Add,         ///< a + b.
    Multiply,    ///< a x b.
    Mix,         ///< From a to b by a factor and a mask.
    Invert,      ///< 1 - a.
    Levels,      ///< Remaps black, white and the middle.
    Coordinates, ///< The plain UV coordinates.
    TileOffset,  ///< Repeats and shifts UVs.
    Rotate,      ///< Turns UVs around the middle.
    Warp,        ///< Bends UVs by a map.
    Material,    ///< The result: a lit surface.
};

inline constexpr std::array kNodeKinds{
    NodeKind::Image,    NodeKind::Color,  NodeKind::Checker,     NodeKind::Noise,
    NodeKind::Gradient, NodeKind::Add,    NodeKind::Multiply,    NodeKind::Mix,
    NodeKind::Invert,   NodeKind::Levels, NodeKind::Coordinates, NodeKind::TileOffset,
    NodeKind::Rotate,   NodeKind::Warp,   NodeKind::Material};

/// The families kinds are grouped in (menus, header colours).
enum class NodeFamily : std::uint8_t { Input, Math, Uv, Output };

[[nodiscard]] NodeFamily familyOf(NodeKind kind) noexcept;

/// What a port carries. Only ports of one type connect.
enum class ValueType : std::uint8_t { Color, Uv };

struct InletSpec {
    std::string_view name;
    ValueType type = ValueType::Color;
    /// The value everywhere while nothing is connected; unused for Uv, which then gets the plain
    /// coordinates.
    Texel fallback;
};

/// A number the user sets on a node.
struct ParamSpec {
    std::string_view name;
    float minimum = 0.0F;
    float maximum = 1.0F;
    float initial = 0.0F;
    bool whole = false; ///< Only whole numbers.
};

/// What every node of a kind has in common.
struct NodeSpec {
    std::string_view title;
    std::span<const InletSpec> inlets;
    std::span<const ParamSpec> params;
    /// What its one outlet carries; none for Material.
    std::optional<ValueType> outlet;
};

[[nodiscard]] NodeSpec nodeSpec(NodeKind kind) noexcept;

using NodeId = std::uint32_t;

/// Identifies a picture in an ImageLibrary; 0 is none.
using ImageId = std::uint32_t;

/// A node: its kind, its top-left corner on the canvas (DIPs), and its settings.
struct Node {
    NodeId id = 0;
    NodeKind kind = NodeKind::Color;
    coil::foundation::Point position;
    std::vector<float> params; ///< One per ParamSpec of its kind.
    ImageId image = 0;         ///< For NodeKind::Image.

    friend bool operator==(const Node&, const Node&) = default;
};

/// A wire from `from`'s outlet into inlet `inlet` of `to`.
struct Link {
    NodeId from = 0;
    NodeId to = 0;
    std::size_t inlet = 0;

    friend constexpr bool operator==(Link, Link) = default;
};

/// What connect() did.
enum class Connection : std::uint8_t {
    Made,         ///< A new link.
    Replaced,     ///< A new link, in place of the one the inlet had.
    Exists,       ///< That very link was already there; nothing changed.
    TypeMismatch, ///< Refused: one end is a colour, the other a UV.
    Cycle,        ///< Refused: the link would close a loop.
    BadPort,      ///< Refused: no such node, outlet or inlet.
};

/// A material: nodes in drawing order (last on top) and the links between them. Each inlet takes
/// at most one link; an outlet may feed any number. Never holds a loop. A value: copying it is how
/// undo keeps earlier states.
class MaterialGraph {
public:
    /// Adds a node of `kind` with its initial settings on top of the others; ids start at 1.
    NodeId add(NodeKind kind, coil::foundation::Point position);

    /// Adds a copy of `node` (settings and position; a new id); returns the new id.
    NodeId addCopy(const Node& node);

    [[nodiscard]] const Node* find(NodeId id) const noexcept;

    /// Moves node `id`; false if there is no such node.
    bool move(NodeId id, coil::foundation::Point position);

    /// Sets parameter `index` of node `id`, limited to its range (and rounded if whole). False if
    /// there is no such parameter or `value` is not a number.
    bool setParam(NodeId id, std::size_t index, float value);

    /// Gives Image node `id` the picture `image`; false if it is not an Image node.
    bool setImage(NodeId id, ImageId image);

    /// Puts node `id` on top of the others.
    void raise(NodeId id);

    /// Removes node `id` and its links; false if there is no such node.
    bool remove(NodeId id);

    /// Links `from`'s outlet into inlet `inlet` of `to`, unless refused.
    [[nodiscard]] Connection connect(NodeId from, NodeId to, std::size_t inlet);

    /// Removes the link into inlet `inlet` of `to` and returns it, if there is one.
    std::optional<Link> disconnect(NodeId to, std::size_t inlet);

    /// The link into inlet `inlet` of `to`, if any.
    [[nodiscard]] std::optional<Link> linkInto(NodeId to, std::size_t inlet) const;

    /// Whether `from`'s outlet feeds any inlet.
    [[nodiscard]] bool feeds(NodeId from) const;

    [[nodiscard]] const std::vector<Node>& nodes() const noexcept { return m_nodes; }

    [[nodiscard]] const std::vector<Link>& links() const noexcept { return m_links; }

    /// Every node after all the nodes that feed it.
    [[nodiscard]] std::vector<NodeId> evaluationOrder() const;

    friend bool operator==(const MaterialGraph&, const MaterialGraph&) = default;

private:
    [[nodiscard]] Node* edit(NodeId id) noexcept;
    [[nodiscard]] bool reaches(NodeId from, NodeId to) const;

    std::vector<Node> m_nodes;
    std::vector<Link> m_links;
    NodeId m_next = 1;
};

/// "Multiply #2".
[[nodiscard]] std::string nodeName(const Node& node);

} // namespace material_editor
