#pragma once

#include "image_library.hpp"
#include "material_graph.hpp"
#include "texture.hpp"

#include <coil/foundation/image.hpp>

#include <cstdint>
#include <map>
#include <vector>

namespace material_editor {

/// Computes every node's picture, and keeps it until something it depends on changes: its own
/// settings, or any node feeding it. Moving nodes, undoing and redoing cost only the nodes whose
/// picture differs.
class Evaluator {
public:
    /// Node outputs and previews are `side` x `side`. Precondition: side >= 2.
    explicit Evaluator(std::uint32_t side);

    [[nodiscard]] std::uint32_t side() const noexcept { return m_side; }

    /// Brings every node of `graph` up to date and forgets nodes that are gone. Returns the nodes
    /// computed anew, sources first.
    std::vector<NodeId> update(const MaterialGraph& graph, const ImageLibrary& library);

    /// Node `id`'s output at the last update(); nullptr for a Material or an unknown node.
    [[nodiscard]] const Texture* output(NodeId id) const;

    /// Node `id`'s preview at the last update(): its colours, its UVs as red and green, or the lit
    /// sphere of a Material. nullptr for an unknown node.
    [[nodiscard]] const coil::Image* preview(NodeId id) const;

    /// Changes whenever node `id`'s preview does, and is never reused; 0 for an unknown node.
    [[nodiscard]] std::uint64_t version(NodeId id) const;

private:
    struct Entry {
        std::uint64_t version = 0; ///< Unique to each computation.
        NodeKind kind = NodeKind::Color;
        std::vector<float> params;
        ImageId image = 0;
        std::vector<std::uint64_t> sources; ///< Each inlet's source version; 0 if unconnected.
        Texture output;
        coil::Image preview;
    };

    void compute(const Node& node, const MaterialGraph& graph, const ImageLibrary& library,
                 Entry& entry) const;

    std::uint32_t m_side;
    Texture m_coordinates;
    std::map<NodeId, Entry> m_entries;
    std::uint64_t m_nextVersion = 1;
};

} // namespace material_editor
