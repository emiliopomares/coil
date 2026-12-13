// NodeGraph: nodes and links, one link per inlet, no loops; node geometry and wire sampling.
#include "node_graph.hpp"

#include <coil/foundation/geometry.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

namespace {

using coil::foundation::Point;
using viewport_demo::Connection;
using viewport_demo::Link;
using viewport_demo::NodeGraph;
using viewport_demo::NodeId;
using viewport_demo::NodeKind;

TEST(NodeGraph, KindsHaveTheirPorts) {
    EXPECT_EQ(viewport_demo::nodeSpec(NodeKind::Source).inlets.size(), 0U);
    EXPECT_EQ(viewport_demo::nodeSpec(NodeKind::Source).outlets.size(), 1U);
    EXPECT_EQ(viewport_demo::nodeSpec(NodeKind::Add).inlets.size(), 2U);
    EXPECT_EQ(viewport_demo::nodeSpec(NodeKind::Add).outlets.size(), 1U);
    EXPECT_EQ(viewport_demo::nodeSpec(NodeKind::Result).inlets.size(), 1U);
    EXPECT_EQ(viewport_demo::nodeSpec(NodeKind::Result).outlets.size(), 0U);
}

TEST(NodeGraph, AddsNodesWithFreshIdsAndRaisesAndMovesThem) {
    NodeGraph graph;
    const NodeId a = graph.add(NodeKind::Source, {.x = 1, .y = 2});
    const NodeId b = graph.add(NodeKind::Add, {.x = 3, .y = 4});
    EXPECT_EQ(a, 1U);
    EXPECT_EQ(b, 2U);
    EXPECT_EQ(viewport_demo::nodeName(*graph.find(b)), "Add #2");
    EXPECT_EQ(graph.find(3), nullptr);

    graph.raise(a);
    ASSERT_EQ(graph.nodes().size(), 2U);
    EXPECT_EQ(graph.nodes().front().id, b);
    EXPECT_EQ(graph.nodes().back().id, a);

    EXPECT_TRUE(graph.move(a, {.x = 10, .y = 20}));
    EXPECT_EQ(graph.find(a)->position, (Point{.x = 10, .y = 20}));
    EXPECT_FALSE(graph.move(99, {}));
}

TEST(NodeGraph, ConnectsAnOutletToInletsAndReplacesAnInletsLink) {
    NodeGraph graph;
    const NodeId one = graph.add(NodeKind::Source, {});
    const NodeId two = graph.add(NodeKind::Source, {});
    const NodeId add = graph.add(NodeKind::Add, {});
    EXPECT_EQ(graph.connect({.node = one}, {.node = add, .port = 0}), Connection::Made);
    EXPECT_EQ(graph.connect({.node = one}, {.node = add, .port = 1}), Connection::Made);
    EXPECT_EQ(graph.connect({.node = one}, {.node = add, .port = 1}), Connection::Exists);
    EXPECT_TRUE(graph.feeds({.node = one}));
    EXPECT_FALSE(graph.feeds({.node = two}));

    EXPECT_EQ(graph.connect({.node = two}, {.node = add, .port = 1}), Connection::Replaced);
    ASSERT_EQ(graph.links().size(), 2U);
    EXPECT_EQ(graph.linkInto({.node = add, .port = 1}),
              (Link{.from = {.node = two}, .to = {.node = add, .port = 1}}));

    EXPECT_EQ(graph.disconnect({.node = add, .port = 0}),
              (Link{.from = {.node = one}, .to = {.node = add, .port = 0}}));
    EXPECT_EQ(graph.disconnect({.node = add, .port = 0}), std::nullopt);
    EXPECT_FALSE(graph.feeds({.node = one}));
}

TEST(NodeGraph, RefusesBadPortsTheSameNodeAndLoops) {
    NodeGraph graph;
    const NodeId source = graph.add(NodeKind::Source, {});
    const NodeId first = graph.add(NodeKind::Add, {});
    const NodeId second = graph.add(NodeKind::Add, {});
    const NodeId result = graph.add(NodeKind::Result, {});
    EXPECT_EQ(graph.connect({.node = source, .port = 1}, {.node = first}), Connection::BadPort);
    EXPECT_EQ(graph.connect({.node = result}, {.node = first}), Connection::BadPort);
    EXPECT_EQ(graph.connect({.node = source}, {.node = first, .port = 2}), Connection::BadPort);
    EXPECT_EQ(graph.connect({.node = 42}, {.node = first}), Connection::BadPort);
    EXPECT_EQ(graph.connect({.node = first}, {.node = first, .port = 1}), Connection::SameNode);

    EXPECT_EQ(graph.connect({.node = first}, {.node = second}), Connection::Made);
    EXPECT_EQ(graph.connect({.node = second}, {.node = first, .port = 1}), Connection::Cycle);
    // Replacing an inlet's link is refused too when the new one would close a loop.
    EXPECT_EQ(graph.connect({.node = source}, {.node = first, .port = 1}), Connection::Made);
    EXPECT_EQ(graph.connect({.node = second}, {.node = first, .port = 1}), Connection::Cycle);
    EXPECT_EQ(graph.links().size(), 2U);
    EXPECT_EQ(graph.connect({.node = second}, {.node = result}), Connection::Made);
}

TEST(NodeGeometry, PortsSitOnTheEdgesOneRowEach) {
    const viewport_demo::Node add{.id = 1, .kind = NodeKind::Add, .position = {.x = 10, .y = 20}};
    const Point origin{.x = 100, .y = 200};
    const coil::foundation::Rect rect = viewport_demo::nodeRect(add, origin);
    EXPECT_EQ(rect.origin, (Point{.x = 110, .y = 220}));
    EXPECT_FLOAT_EQ(rect.size.width, viewport_demo::kNodeWidth);
    EXPECT_FLOAT_EQ(rect.size.height, viewport_demo::kNodeHeader + (2 * viewport_demo::kPortRow) +
                                          viewport_demo::kNodeBottomPadding);
    EXPECT_EQ(viewport_demo::inletPoint(add, 1, origin),
              (Point{.x = 110,
                     .y = 220 + viewport_demo::kNodeHeader + (1.5F * viewport_demo::kPortRow)}));
    EXPECT_EQ(viewport_demo::outletPoint(add, 0, origin),
              (Point{.x = 260,
                     .y = 220 + viewport_demo::kNodeHeader + (0.5F * viewport_demo::kPortRow)}));
}

/// The longest distance between neighbouring points.
float widestGap(const std::vector<Point>& points) {
    float widest = 0.0F;
    for (std::size_t i = 1; i < points.size(); ++i) {
        widest = std::max(widest, std::hypot(points.at(i).x - points.at(i - 1).x,
                                             points.at(i).y - points.at(i - 1).y));
    }
    return widest;
}

TEST(NodeGeometry, WirePointsRunFromEndToEndEvenlySpaced) {
    const Point from{.x = 0, .y = 0};
    const Point to{.x = 200, .y = 100};
    const std::vector<Point> points = viewport_demo::wirePoints(from, to, 2.0F);
    ASSERT_GT(points.size(), 100U); // the curve is longer than the straight 224 DIPs
    EXPECT_EQ(points.front(), from);
    EXPECT_EQ(points.back(), to);
    EXPECT_LE(widestGap(points), 2.0F + 1e-3F);
    // It leaves the outlet heading right and enters the inlet from the left.
    EXPECT_GT(points.at(3).x, from.x);
    EXPECT_NEAR(points.at(3).y, from.y, 0.5F);
    EXPECT_LT(points.at(points.size() - 4).x, to.x);
    EXPECT_NEAR(points.at(points.size() - 4).y, to.y, 0.5F);
}

TEST(NodeGeometry, AWireToAnInletOnTheLeftStillLeavesRightAndEntersFromTheLeft) {
    const Point from{.x = 200, .y = 0};
    const Point to{.x = 0, .y = 50};
    const std::vector<Point> points = viewport_demo::wirePoints(from, to, 1.0F);
    EXPECT_EQ(points.front(), from);
    EXPECT_EQ(points.back(), to);
    EXPECT_GT(points.at(5).x, from.x);
    EXPECT_LT(points.at(points.size() - 6).x, to.x);
}

TEST(NodeGraph, RemovingANodeTakesItsLinksButKeepsTheOthersAndNeverReusesItsId) {
    NodeGraph graph;
    const NodeId a = graph.add(NodeKind::Source, {});
    const NodeId b = graph.add(NodeKind::Add, {});
    const NodeId c = graph.add(NodeKind::Result, {});
    const NodeId d = graph.add(NodeKind::Source, {});
    ASSERT_EQ(graph.connect({.node = a, .port = 0}, {.node = b, .port = 0}), Connection::Made);
    ASSERT_EQ(graph.connect({.node = d, .port = 0}, {.node = b, .port = 1}), Connection::Made);
    ASSERT_EQ(graph.connect({.node = b, .port = 0}, {.node = c, .port = 0}), Connection::Made);

    EXPECT_TRUE(graph.remove(a));
    EXPECT_EQ(graph.find(a), nullptr);
    EXPECT_EQ(graph.nodes().size(), 3U);
    EXPECT_EQ(graph.links().size(), 2U);
    EXPECT_FALSE(graph.remove(a));
    EXPECT_EQ(graph.add(NodeKind::Source, {}), 5U);
}

TEST(NodeGraph, DisconnectAllRemovesOnlyTheNodesOwnLinks) {
    NodeGraph graph;
    const NodeId a = graph.add(NodeKind::Source, {});
    const NodeId b = graph.add(NodeKind::Add, {});
    const NodeId c = graph.add(NodeKind::Result, {});
    const NodeId d = graph.add(NodeKind::Source, {});
    const NodeId e = graph.add(NodeKind::Add, {});
    ASSERT_EQ(graph.connect({.node = a, .port = 0}, {.node = b, .port = 0}), Connection::Made);
    ASSERT_EQ(graph.connect({.node = d, .port = 0}, {.node = e, .port = 0}), Connection::Made);
    ASSERT_EQ(graph.connect({.node = b, .port = 0}, {.node = c, .port = 0}), Connection::Made);

    const std::vector<Link> removed = graph.disconnectAll(b);
    EXPECT_EQ(removed,
              (std::vector<Link>{{.from = {.node = a, .port = 0}, .to = {.node = b, .port = 0}},
                                 {.from = {.node = b, .port = 0}, .to = {.node = c, .port = 0}}}));
    EXPECT_EQ(graph.links().size(), 1U);
    EXPECT_EQ(graph.nodes().size(), 5U);
    EXPECT_TRUE(graph.disconnectAll(b).empty());
}

} // namespace
