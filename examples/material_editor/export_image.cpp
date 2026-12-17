#include "export_image.hpp"

#include "document.hpp"
#include "image_library.hpp"
#include "material_graph.hpp"
#include "node_ops.hpp"
#include "texture.hpp"

#include <coil/core/command_router.hpp>
#include <coil/foundation/error.hpp>
#include <coil/foundation/image.hpp>
#include <coil/foundation/value.hpp>
#include <coil/tasks/task_scheduler.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <ranges>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace material_editor {

namespace {

using coil::foundation::ErrorCode;
using coil::foundation::Expected;
using coil::foundation::Value;

/// Node `id` after all the nodes that feed it, directly or not.
[[nodiscard]] std::vector<NodeId> nodesFor(const MaterialGraph& graph, NodeId id) {
    std::vector<NodeId> order = graph.evaluationOrder();
    std::vector<NodeId> needed{id};
    // Backwards, a node comes after all those that it feeds.
    for (const NodeId node : order | std::views::reverse) {
        if (std::ranges::any_of(graph.links(), [&needed, node](Link link) {
                return link.from == node && std::ranges::contains(needed, link.to);
            })) {
            needed.push_back(node);
        }
    }
    std::erase_if(order, [&needed](NodeId node) { return !std::ranges::contains(needed, node); });
    return order;
}

/// How many of `nodes` each node feeds, counting every wire.
[[nodiscard]] std::map<NodeId, std::size_t> usesIn(const MaterialGraph& graph,
                                                   const std::vector<NodeId>& nodes) {
    std::map<NodeId, std::size_t> uses;
    for (const Link& link : graph.links()) {
        if (std::ranges::contains(nodes, link.to)) {
            ++uses[link.from];
        }
    }
    return uses;
}

} // namespace

Expected<coil::Image> renderPicture(const MaterialGraph& graph, const ImageLibrary& library,
                                    NodeId id, std::uint32_t side, const std::stop_token& stop,
                                    const std::function<void(double)>& report) {
    const Node* const wanted = graph.find(id);
    if (wanted == nullptr) {
        return coil::foundation::makeUnexpected(ErrorCode::NotFound, "there is no such node");
    }
    const std::vector<NodeId> order = nodesFor(graph, id);
    std::map<NodeId, std::size_t> uses = usesIn(graph, order);
    const Texture plain = coordinates(side);
    std::map<NodeId, Texture> outputs;
    std::size_t done = 0;
    for (const NodeId next : order) {
        if (stop.stop_requested()) {
            return coil::foundation::makeUnexpected(ErrorCode::Cancelled);
        }
        report(static_cast<double>(done++) / static_cast<double>(order.size()));
        const Node& node = *graph.find(next);
        const std::vector<Input> inputs =
            inputsOf(node, graph, plain, [&outputs](NodeId from) { return &outputs.at(from); });
        if (next == id && !nodeSpec(node.kind).outlet) {
            return renderMaterial(node, inputs, side);
        }
        outputs.emplace(next, evaluate(node, inputs, pyramidOf(node, library), side));
        for (std::size_t inlet = 0; inlet < inputs.size(); ++inlet) {
            const auto link = graph.linkInto(next, inlet);
            if (link && --uses.at(link->from) == 0) {
                outputs.erase(link->from);
            }
        }
    }
    return pictureOf(*wanted, outputs.at(id));
}

coil::core::CommandHandler
exportHandler(const Document& document, coil::tasks::TaskScheduler& background, ImageWriter write) {
    return [&document, &background, write = std::move(write)](
               const coil::core::Command& command, const coil::core::CommandContext& context) {
        // Copies, so that the user may go on editing.
        return coil::tasks::runOn(
            background,
            [graph = document.graph(), library = document.library(), args = command.args,
             report = context.reportProgress,
             write](const std::stop_token& stop) -> Expected<Value> {
                const auto node = static_cast<NodeId>(args.at("node").valueOr(std::int64_t{0}));
                const auto side =
                    static_cast<std::uint32_t>(args.at("side").valueOr(std::int64_t{kExportSide}));
                // The file takes about as long as a few nodes.
                constexpr double kRendering = 0.8;
                const Expected<coil::Image> picture =
                    renderPicture(graph, library, node, side, stop,
                                  [&report](double part) { report(part * kRendering); });
                if (!picture) {
                    return std::unexpected{picture.error()};
                }
                if (stop.stop_requested()) {
                    return coil::foundation::makeUnexpected(ErrorCode::Cancelled);
                }
                report(kRendering);
                const Expected<void> written =
                    write(args.at("path").valueOr(std::string{}), *picture);
                return written ? Expected<Value>{Value{}} : std::unexpected{written.error()};
            });
    };
}

} // namespace material_editor
