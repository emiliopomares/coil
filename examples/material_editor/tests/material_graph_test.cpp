// The material graph: typed ports, no loops, limited parameters, and an order to compute it in.
#include "material_graph.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string_view>
#include <vector>

namespace {

using material_editor::Connection;
using material_editor::Link;
using material_editor::MaterialGraph;
using material_editor::Node;
using material_editor::NodeId;
using material_editor::NodeKind;

/// Parameter `index` of node `id`, or -1.
float paramOf(const MaterialGraph& graph, NodeId id, std::size_t index) {
    const Node* const node = graph.find(id);
    return node != nullptr && index < node->params.size() ? node->params.at(index) : -1.0F;
}

/// Where `id` is in `order`.
std::ptrdiff_t place(const std::vector<NodeId>& order, NodeId id) {
    return std::distance(order.begin(), std::ranges::find(order, id));
}

TEST(MaterialGraph, NodesStartWithTheirInitialSettingsWhichStayInRange) {
    MaterialGraph graph;
    const NodeId noise = graph.add(NodeKind::Noise, {.x = 1, .y = 2});
    EXPECT_EQ(paramOf(graph, noise, 0), 6.0F);
    EXPECT_TRUE(graph.setParam(noise, 0, 7.6F));
    EXPECT_EQ(paramOf(graph, noise, 0), 8.0F) << "a whole number";
    EXPECT_TRUE(graph.setParam(noise, 0, 1000.0F));
    EXPECT_EQ(paramOf(graph, noise, 0), 32.0F);
    EXPECT_FALSE(graph.setParam(noise, 2, 1.0F)) << "no such parameter";
    EXPECT_FALSE(graph.setParam(noise, 0, NAN));
    EXPECT_FALSE(graph.setParam(99, 0, 1.0F));
    EXPECT_FALSE(graph.setImage(noise, 1)) << "only Image nodes have a picture";
    EXPECT_TRUE(graph.setImage(graph.add(NodeKind::Image, {}), 1));
}

TEST(MaterialGraph, OnlyPortsOfOneTypeConnect) {
    MaterialGraph graph;
    const NodeId color = graph.add(NodeKind::Color, {});
    const NodeId rotate = graph.add(NodeKind::Rotate, {});
    const NodeId image = graph.add(NodeKind::Image, {});
    const NodeId material = graph.add(NodeKind::Material, {});
    EXPECT_EQ(graph.connect(rotate, image, 0), Connection::Made);
    EXPECT_EQ(graph.connect(color, image, 0), Connection::TypeMismatch);
    EXPECT_EQ(graph.connect(rotate, material, 0), Connection::TypeMismatch);
    EXPECT_EQ(graph.connect(image, material, 3), Connection::Made);
    EXPECT_EQ(graph.connect(image, material, 4), Connection::BadPort);
    EXPECT_EQ(graph.connect(material, image, 0), Connection::BadPort) << "it has no outlet";
    EXPECT_EQ(graph.connect(99, image, 0), Connection::BadPort);
    EXPECT_EQ(graph.links(), (std::vector<Link>{{.from = rotate, .to = image, .inlet = 0},
                                                {.from = image, .to = material, .inlet = 3}}));
}

TEST(MaterialGraph, AnInletTakesOneLinkAndLoopsAreRefused) {
    MaterialGraph graph;
    const NodeId a = graph.add(NodeKind::Invert, {});
    const NodeId b = graph.add(NodeKind::Invert, {});
    const NodeId c = graph.add(NodeKind::Add, {});
    EXPECT_EQ(graph.connect(a, b, 0), Connection::Made);
    EXPECT_EQ(graph.connect(b, c, 0), Connection::Made);
    EXPECT_EQ(graph.connect(c, a, 0), Connection::Cycle);
    EXPECT_EQ(graph.connect(a, a, 0), Connection::Cycle);
    EXPECT_EQ(graph.connect(b, c, 0), Connection::Exists);
    EXPECT_EQ(graph.connect(a, c, 0), Connection::Replaced);
    EXPECT_EQ(graph.linkInto(c, 0), (Link{.from = a, .to = c, .inlet = 0}));
    EXPECT_EQ(graph.connect(a, c, 1), Connection::Made) << "another inlet of the same node";
    EXPECT_EQ(graph.disconnect(c, 0), (Link{.from = a, .to = c, .inlet = 0}));
    EXPECT_EQ(graph.disconnect(c, 0), std::nullopt);
    EXPECT_TRUE(graph.linkInto(c, 1).has_value());
}

TEST(MaterialGraph, RemovingANodeTakesItsLinksAndCopiesKeepTheirSettings) {
    MaterialGraph graph;
    const NodeId color = graph.add(NodeKind::Color, {});
    const NodeId invert = graph.add(NodeKind::Invert, {});
    ASSERT_EQ(graph.connect(color, invert, 0), Connection::Made);
    EXPECT_TRUE(graph.feeds(color));
    ASSERT_TRUE(graph.setParam(color, 0, 0.125F));
    const NodeId copy = graph.addCopy(graph.nodes().front());
    EXPECT_EQ(paramOf(graph, copy, 0), 0.125F);
    EXPECT_NE(copy, color);
    EXPECT_FALSE(graph.feeds(copy));
    EXPECT_TRUE(graph.remove(color));
    EXPECT_FALSE(graph.remove(color));
    EXPECT_TRUE(graph.links().empty());
}

TEST(MaterialGraph, SourcesComeBeforeWhatTheyFeedWhateverTheDrawingOrder) {
    MaterialGraph graph;
    const NodeId material = graph.add(NodeKind::Material, {});
    const NodeId sum = graph.add(NodeKind::Add, {});
    const NodeId color = graph.add(NodeKind::Color, {});
    ASSERT_EQ(graph.connect(sum, material, 0), Connection::Made);
    ASSERT_EQ(graph.connect(color, sum, 0), Connection::Made);
    ASSERT_EQ(graph.connect(color, sum, 1), Connection::Made);
    graph.raise(color);
    const std::vector<NodeId> order = graph.evaluationOrder();
    EXPECT_EQ(order.size(), 3U);
    EXPECT_LT(place(order, color), place(order, sum));
    EXPECT_LT(place(order, sum), place(order, material));
}

/// The names of `spec`'s parameters whose initial value is out of range.
std::vector<std::string_view> outOfRange(const material_editor::NodeSpec& spec) {
    std::vector<std::string_view> names;
    for (const material_editor::ParamSpec& param : spec.params) {
        if (param.initial < param.minimum || param.initial > param.maximum) {
            names.push_back(param.name);
        }
    }
    return names;
}

TEST(MaterialGraph, EveryKindHasATitleAndSettingsThatStartInRange) {
    for (const NodeKind kind : material_editor::kNodeKinds) {
        const material_editor::NodeSpec spec = nodeSpec(kind);
        EXPECT_FALSE(spec.title.empty());
        EXPECT_EQ(outOfRange(spec), std::vector<std::string_view>{}) << spec.title;
        EXPECT_EQ(spec.outlet.has_value(), kind != NodeKind::Material) << spec.title;
    }
}

} // namespace
