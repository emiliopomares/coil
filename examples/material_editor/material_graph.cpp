#include "material_graph.hpp"

#include "texture.hpp"

#include <coil/foundation/geometry.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace material_editor {

namespace {

using coil::foundation::Point;

constexpr Texel kBlack{};
constexpr Texel kWhite{.r = 1.0F, .g = 1.0F, .b = 1.0F};
constexpr Texel kGrey{.r = 0.5F, .g = 0.5F, .b = 0.5F};

constexpr InletSpec kUvInlet{.name = "UV", .type = ValueType::Uv, .fallback = {}};

constexpr std::array kOnlyUv{kUvInlet};
constexpr std::array kSum{InletSpec{.name = "A", .fallback = kBlack},
                          InletSpec{.name = "B", .fallback = kBlack}};
constexpr std::array kProduct{InletSpec{.name = "A", .fallback = kWhite},
                              InletSpec{.name = "B", .fallback = kWhite}};
constexpr std::array kMixed{InletSpec{.name = "A", .fallback = kBlack},
                            InletSpec{.name = "B", .fallback = kWhite},
                            InletSpec{.name = "Mask", .fallback = kWhite}};
constexpr std::array kOneColor{InletSpec{.name = "Color", .fallback = kBlack}};
constexpr std::array kWarped{kUvInlet, InletSpec{.name = "Map", .fallback = kGrey}};
constexpr std::array kSurface{
    InletSpec{.name = "Base color", .fallback = {.r = 0.8F, .g = 0.8F, .b = 0.8F}},
    InletSpec{.name = "Roughness", .fallback = kWhite},
    InletSpec{.name = "Metallic", .fallback = kWhite},
    InletSpec{.name = "Normal", .fallback = {.r = 0.5F, .g = 0.5F, .b = 1.0F}}};

constexpr std::array kRgb{ParamSpec{.name = "Red", .initial = 0.8F},
                          ParamSpec{.name = "Green", .initial = 0.35F},
                          ParamSpec{.name = "Blue", .initial = 0.2F}};
constexpr std::array kCheckerParams{
    ParamSpec{.name = "Squares", .minimum = 2, .maximum = 32, .initial = 8, .whole = true}};
constexpr std::array kNoiseParams{
    ParamSpec{.name = "Scale", .minimum = 1, .maximum = 32, .initial = 6, .whole = true},
    ParamSpec{.name = "Detail", .minimum = 1, .maximum = 6, .initial = 4, .whole = true}};
constexpr std::array kAngle{ParamSpec{.name = "Angle", .maximum = 360.0F}};
constexpr std::array kAmount{ParamSpec{.name = "Amount", .initial = 1.0F}};
constexpr std::array kFactor{ParamSpec{.name = "Factor", .initial = 0.5F}};
constexpr std::array kLevelsParams{
    ParamSpec{.name = "Black"}, ParamSpec{.name = "White", .initial = 1.0F},
    ParamSpec{.name = "Gamma", .minimum = 0.1F, .maximum = 4.0F, .initial = 1.0F}};
constexpr std::array kTileParams{
    ParamSpec{.name = "Tile U", .minimum = 0.1F, .maximum = 8.0F, .initial = 2.0F},
    ParamSpec{.name = "Tile V", .minimum = 0.1F, .maximum = 8.0F, .initial = 2.0F},
    ParamSpec{.name = "Offset U"}, ParamSpec{.name = "Offset V"}};
constexpr std::array kStrength{ParamSpec{.name = "Strength", .maximum = 0.5F, .initial = 0.1F}};
constexpr std::array kSurfaceParams{ParamSpec{.name = "Roughness", .initial = 0.5F},
                                    ParamSpec{.name = "Metallic"}};

} // namespace

NodeFamily familyOf(NodeKind kind) noexcept {
    switch (kind) {
    case NodeKind::Image:
    case NodeKind::Color:
    case NodeKind::Checker:
    case NodeKind::Noise:
    case NodeKind::Gradient:
        return NodeFamily::Input;
    case NodeKind::Add:
    case NodeKind::Multiply:
    case NodeKind::Mix:
    case NodeKind::Invert:
    case NodeKind::Levels:
        return NodeFamily::Math;
    case NodeKind::Coordinates:
    case NodeKind::TileOffset:
    case NodeKind::Rotate:
    case NodeKind::Warp:
        return NodeFamily::Uv;
    case NodeKind::Material:
        break;
    }
    return NodeFamily::Output;
}

NodeSpec nodeSpec(NodeKind kind) noexcept {
    using enum ValueType;
    switch (kind) {
    case NodeKind::Image:
        return {.title = "Image", .inlets = kOnlyUv, .params = {}, .outlet = Color};
    case NodeKind::Color:
        return {.title = "Color", .inlets = {}, .params = kRgb, .outlet = Color};
    case NodeKind::Checker:
        return {.title = "Checker", .inlets = kOnlyUv, .params = kCheckerParams, .outlet = Color};
    case NodeKind::Noise:
        return {.title = "Noise", .inlets = kOnlyUv, .params = kNoiseParams, .outlet = Color};
    case NodeKind::Gradient:
        return {.title = "Gradient", .inlets = kOnlyUv, .params = kAngle, .outlet = Color};
    case NodeKind::Add:
        return {.title = "Add", .inlets = kSum, .params = kAmount, .outlet = Color};
    case NodeKind::Multiply:
        return {.title = "Multiply", .inlets = kProduct, .params = kAmount, .outlet = Color};
    case NodeKind::Mix:
        return {.title = "Mix", .inlets = kMixed, .params = kFactor, .outlet = Color};
    case NodeKind::Invert:
        return {.title = "Invert", .inlets = kOneColor, .params = {}, .outlet = Color};
    case NodeKind::Levels:
        return {.title = "Levels", .inlets = kOneColor, .params = kLevelsParams, .outlet = Color};
    case NodeKind::Coordinates:
        return {.title = "Coordinates", .inlets = {}, .params = {}, .outlet = Uv};
    case NodeKind::TileOffset:
        return {.title = "Tile & offset", .inlets = kOnlyUv, .params = kTileParams, .outlet = Uv};
    case NodeKind::Rotate:
        return {.title = "Rotate", .inlets = kOnlyUv, .params = kAngle, .outlet = Uv};
    case NodeKind::Warp:
        return {.title = "Warp", .inlets = kWarped, .params = kStrength, .outlet = Uv};
    case NodeKind::Material:
        return {.title = "Material",
                .inlets = kSurface,
                .params = kSurfaceParams,
                .outlet = std::nullopt};
    }
    return {};
}

NodeId MaterialGraph::add(NodeKind kind, Point position) {
    Node node{.id = m_next++, .kind = kind, .position = position, .params = {}, .image = 0};
    std::ranges::transform(nodeSpec(kind).params, std::back_inserter(node.params),
                           &ParamSpec::initial);
    m_nodes.push_back(std::move(node));
    return m_nodes.back().id;
}

NodeId MaterialGraph::addCopy(const Node& node) {
    Node copy = node;
    copy.id = m_next++;
    m_nodes.push_back(std::move(copy));
    return m_nodes.back().id;
}

const Node* MaterialGraph::find(NodeId id) const noexcept {
    const auto found = std::ranges::find(m_nodes, id, &Node::id);
    return found == m_nodes.end() ? nullptr : &*found;
}

Node* MaterialGraph::edit(NodeId id) noexcept {
    const auto found = std::ranges::find(m_nodes, id, &Node::id);
    return found == m_nodes.end() ? nullptr : &*found;
}

bool MaterialGraph::move(NodeId id, Point position) {
    Node* const node = edit(id);
    if (node == nullptr) {
        return false;
    }
    node->position = position;
    return true;
}

bool MaterialGraph::setParam(NodeId id, std::size_t index, float value) {
    Node* const node = edit(id);
    if (node == nullptr || index >= node->params.size() || std::isnan(value)) {
        return false;
    }
    const ParamSpec& spec =
        *std::next(nodeSpec(node->kind).params.begin(), static_cast<std::ptrdiff_t>(index));
    const float limited = std::clamp(value, spec.minimum, spec.maximum);
    node->params.at(index) = spec.whole ? std::round(limited) : limited;
    return true;
}

bool MaterialGraph::setImage(NodeId id, ImageId image) {
    Node* const node = edit(id);
    if (node == nullptr || node->kind != NodeKind::Image) {
        return false;
    }
    node->image = image;
    return true;
}

void MaterialGraph::raise(NodeId id) {
    const auto found = std::ranges::find(m_nodes, id, &Node::id);
    if (found != m_nodes.end()) {
        std::rotate(found, std::next(found), m_nodes.end());
    }
}

bool MaterialGraph::remove(NodeId id) {
    std::erase_if(m_links, [id](Link link) { return link.from == id || link.to == id; });
    return std::erase_if(m_nodes, [id](const Node& node) { return node.id == id; }) > 0;
}

Connection MaterialGraph::connect(NodeId from, NodeId to, std::size_t inlet) {
    const Node* const source = find(from);
    const Node* const target = find(to);
    if (source == nullptr || target == nullptr) {
        return Connection::BadPort;
    }
    const std::optional<ValueType> outlet = nodeSpec(source->kind).outlet;
    const std::span<const InletSpec> inlets = nodeSpec(target->kind).inlets;
    if (!outlet || inlet >= inlets.size()) {
        return Connection::BadPort;
    }
    if (std::next(inlets.begin(), static_cast<std::ptrdiff_t>(inlet))->type != *outlet) {
        return Connection::TypeMismatch;
    }
    // A link from -> to closes a loop if `to` already feeds `from` (or is it).
    if (reaches(to, from)) {
        return Connection::Cycle;
    }
    const Link link{.from = from, .to = to, .inlet = inlet};
    const auto existing = std::ranges::find_if(
        m_links, [&](Link each) { return each.to == to && each.inlet == inlet; });
    if (existing == m_links.end()) {
        m_links.push_back(link);
        return Connection::Made;
    }
    if (*existing == link) {
        return Connection::Exists;
    }
    *existing = link;
    return Connection::Replaced;
}

std::optional<Link> MaterialGraph::disconnect(NodeId to, std::size_t inlet) {
    const std::optional<Link> link = linkInto(to, inlet);
    if (link) {
        std::erase(m_links, *link);
    }
    return link;
}

std::optional<Link> MaterialGraph::linkInto(NodeId to, std::size_t inlet) const {
    const auto found = std::ranges::find_if(
        m_links, [&](Link each) { return each.to == to && each.inlet == inlet; });
    return found == m_links.end() ? std::nullopt : std::optional{*found};
}

bool MaterialGraph::feeds(NodeId from) const {
    return std::ranges::contains(m_links, from, &Link::from);
}

std::vector<NodeId> MaterialGraph::evaluationOrder() const {
    std::vector<NodeId> order;
    order.reserve(m_nodes.size());
    // Each pass takes the nodes whose sources are all in; without loops, every pass takes one.
    while (order.size() < m_nodes.size()) {
        const std::size_t before = order.size();
        for (const Node& node : m_nodes) {
            const bool ready = std::ranges::all_of(m_links, [&](Link link) {
                return link.to != node.id || std::ranges::contains(order, link.from);
            });
            if (ready && !std::ranges::contains(order, node.id)) {
                order.push_back(node.id);
            }
        }
        if (order.size() == before) {
            break;
        }
    }
    return order;
}

bool MaterialGraph::reaches(NodeId from, NodeId to) const {
    std::vector<NodeId> seen{from};
    for (std::size_t next = 0; next < seen.size(); ++next) {
        const NodeId at = seen.at(next);
        if (at == to) {
            return true;
        }
        for (const Link& link : m_links) {
            if (link.from == at && !std::ranges::contains(seen, link.to)) {
                seen.push_back(link.to);
            }
        }
    }
    return false;
}

std::string nodeName(const Node& node) {
    return std::format("{} #{}", nodeSpec(node.kind).title, node.id);
}

} // namespace material_editor
