#include "evaluator.hpp"

#include "image_library.hpp"
#include "material_graph.hpp"
#include "node_ops.hpp"
#include "texture.hpp"

#include <coil/foundation/assert.hpp>
#include <coil/foundation/image.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace material_editor {

Evaluator::Evaluator(std::uint32_t side)
    : m_side(side)
    , m_coordinates(coordinates(side)) {
    COIL_EXPECTS(side >= 2);
}

std::vector<NodeId> Evaluator::update(const MaterialGraph& graph, const ImageLibrary& library) {
    std::erase_if(m_entries,
                  [&graph](const auto& entry) { return graph.find(entry.first) == nullptr; });
    std::vector<NodeId> computed;
    for (const NodeId id : graph.evaluationOrder()) {
        const Node& node = *graph.find(id);
        std::vector<std::uint64_t> sources;
        for (std::size_t inlet = 0; inlet < nodeSpec(node.kind).inlets.size(); ++inlet) {
            const std::optional<Link> link = graph.linkInto(id, inlet);
            sources.push_back(link ? m_entries.at(link->from).version : 0);
        }
        Entry& entry = m_entries[id];
        if (entry.version != 0 && entry.kind == node.kind && entry.params == node.params &&
            entry.image == node.image && entry.sources == sources) {
            continue;
        }
        entry.version = m_nextVersion++;
        entry.kind = node.kind;
        entry.params = node.params;
        entry.image = node.image;
        entry.sources = std::move(sources);
        compute(node, graph, library, entry);
        computed.push_back(id);
    }
    return computed;
}

void Evaluator::compute(const Node& node, const MaterialGraph& graph, const ImageLibrary& library,
                        Entry& entry) const {
    const NodeSpec spec = nodeSpec(node.kind);
    std::vector<Input> inputs;
    for (const InletSpec& inlet : spec.inlets) {
        const std::optional<Link> link = graph.linkInto(node.id, inputs.size());
        Input input{.texture = nullptr, .fallback = inlet.fallback};
        if (link) {
            input.texture = &m_entries.at(link->from).output;
        } else if (inlet.type == ValueType::Uv) {
            input.texture = &m_coordinates;
        }
        inputs.push_back(input);
    }
    if (!spec.outlet) {
        entry.output = {};
        entry.preview = renderMaterial(node, inputs, m_side);
        return;
    }
    const Picture* const picture = library.find(node.image);
    entry.output = evaluate(node, inputs, picture != nullptr ? &picture->pyramid : nullptr, m_side);
    entry.preview = *spec.outlet == ValueType::Uv ? uvImage(entry.output) : toImage(entry.output);
}

const Texture* Evaluator::output(NodeId id) const {
    const auto found = m_entries.find(id);
    return found == m_entries.end() || found->second.output.empty() ? nullptr
                                                                    : &found->second.output;
}

const coil::Image* Evaluator::preview(NodeId id) const {
    const auto found = m_entries.find(id);
    return found == m_entries.end() ? nullptr : &found->second.preview;
}

std::uint64_t Evaluator::version(NodeId id) const {
    const auto found = m_entries.find(id);
    return found == m_entries.end() ? 0 : found->second.version;
}

} // namespace material_editor
