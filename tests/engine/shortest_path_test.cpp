#include "cuecut/engine/shortest_path.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <utility>
#include <vector>

using cuecut::engine::dijkstra;
using cuecut::engine::DistanceMatrix;
using cuecut::engine::floyd_warshall;
using cuecut::engine::NodePair;
using cuecut::engine::PathLength;
using cuecut::engine::Result;
using cuecut::engine::ShortestPaths;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::WeightedGraph;

namespace {

using Node = WeightedGraph::Node;
using Opt = std::optional<PathLength>;

struct E {
    Node from;
    Node to;
    PathLength weight;
};

WeightedGraph make_graph(Node nodes, const std::vector<E>& edges) {
    WeightedGraph graph = WeightedGraph::create(nodes).value();
    for (const E& e : edges) {
        const Status status = graph.add_edge(e.from, e.to, e.weight);
        EXPECT_TRUE(status.ok()) << status.to_string();
    }
    return graph;
}

// The classic five-node example: shortest distances from 0 are 0, 8, 9, 5, 7.
WeightedGraph classic() {
    return make_graph(5, {{0, 1, 10},
                          {0, 3, 5},
                          {1, 2, 1},
                          {1, 3, 2},
                          {2, 4, 4},
                          {3, 1, 3},
                          {3, 2, 9},
                          {3, 4, 2},
                          {4, 0, 7},
                          {4, 2, 6}});
}

std::vector<Opt> distances(const ShortestPaths& paths) {
    std::vector<Opt> out;
    for (std::size_t i = 0; i < paths.node_count(); ++i) {
        out.push_back(paths.distance(static_cast<Node>(i)));
    }
    return out;
}

}  // namespace

// ---- WeightedGraph ----

TEST(WeightedGraph, StartsWithTheRequestedNodesAndNoEdges) {
    const WeightedGraph graph = WeightedGraph::create(4).value();
    EXPECT_EQ(graph.node_count(), 4U);
    EXPECT_EQ(graph.edge_count(), 0U);
    EXPECT_TRUE(graph.edges_from(2).empty());
}

TEST(WeightedGraph, RejectsANegativeNodeCount) {
    EXPECT_EQ(WeightedGraph::create(-1).status().code(), StatusCode::InvalidArgument);
}

TEST(WeightedGraph, RejectsBadNodesAndNegativeWeightsAndChangesNothing) {
    WeightedGraph graph = WeightedGraph::create(2).value();
    EXPECT_EQ(graph.add_edge(0, 2, 1).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(graph.add_edge(-1, 0, 1).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(graph.add_edge(0, 1, -1).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(graph.edge_count(), 0U);
    EXPECT_TRUE(graph.add_edge(0, 1, 0).ok());  // zero weight is fine
    EXPECT_EQ(graph.edge_count(), 1U);
}

// ---- Dijkstra ----

TEST(Dijkstra, KnownGraphGivesKnownDistancesAndPaths) {
    const ShortestPaths paths = dijkstra(classic(), 0).value();
    const std::vector<Opt> expected{0, 8, 9, 5, 7};
    EXPECT_EQ(distances(paths), expected);
    EXPECT_EQ(paths.source(), 0);
    EXPECT_EQ(paths.path_to(2).value(), (std::vector<Node>{0, 3, 1, 2}));
    EXPECT_EQ(paths.path_to(4).value(), (std::vector<Node>{0, 3, 4}));
    EXPECT_TRUE(paths.unreachable().empty());
}

TEST(Dijkstra, SourceIsAtDistanceZeroWithAOneNodePath) {
    const ShortestPaths paths = dijkstra(classic(), 3).value();
    EXPECT_EQ(paths.distance(3), Opt{0});
    EXPECT_EQ(paths.path_to(3).value(), std::vector<Node>{3});
}

TEST(Dijkstra, ReportsUnreachableNodesAsNoDistanceNotZero) {
    const WeightedGraph graph = make_graph(5, {{0, 1, 4}, {1, 2, 1}, {3, 4, 1}});
    const ShortestPaths paths = dijkstra(graph, 0).value();
    EXPECT_EQ(paths.distance(2), Opt{5});
    EXPECT_FALSE(paths.distance(3).has_value());
    EXPECT_FALSE(paths.reachable(4));
    EXPECT_FALSE(paths.path_to(4).has_value());
    EXPECT_EQ(paths.unreachable(), (std::vector<Node>{3, 4}));
}

TEST(Dijkstra, EdgesAreDirected) {
    const WeightedGraph graph = make_graph(2, {{0, 1, 3}});
    EXPECT_EQ(dijkstra(graph, 0).value().distance(1), Opt{3});
    EXPECT_FALSE(dijkstra(graph, 1).value().reachable(0));
}

TEST(Dijkstra, UsesTheLightestParallelEdgeAndIgnoresSelfLoops) {
    const WeightedGraph graph =
        make_graph(2, {{0, 1, 9}, {0, 1, 4}, {0, 1, 7}, {0, 0, 1}, {1, 1, 0}});
    const ShortestPaths paths = dijkstra(graph, 0).value();
    EXPECT_EQ(paths.distance(1), Opt{4});
    EXPECT_EQ(paths.distance(0), Opt{0});
}

TEST(Dijkstra, ZeroWeightEdgesAndZeroWeightCyclesTerminate) {
    const WeightedGraph graph = make_graph(4, {{0, 1, 0}, {1, 2, 0}, {2, 1, 0}, {2, 3, 5}});
    const ShortestPaths paths = dijkstra(graph, 0).value();
    const std::vector<Opt> expected{0, 0, 0, 5};
    EXPECT_EQ(distances(paths), expected);
    EXPECT_EQ(paths.path_to(3).value(), (std::vector<Node>{0, 1, 2, 3}));
}

TEST(Dijkstra, EqualLengthPathsGiveTheSamePathWhateverTheEdgeOrder) {
    // Two routes of length 2 from 0 to 3: via 1 and via 2. Node 1 settles first.
    const WeightedGraph a = make_graph(4, {{0, 1, 1}, {0, 2, 1}, {1, 3, 1}, {2, 3, 1}});
    const WeightedGraph b = make_graph(4, {{2, 3, 1}, {1, 3, 1}, {0, 2, 1}, {0, 1, 1}});
    EXPECT_EQ(dijkstra(a, 0).value().path_to(3).value(), (std::vector<Node>{0, 1, 3}));
    EXPECT_EQ(dijkstra(b, 0).value().path_to(3).value(), (std::vector<Node>{0, 1, 3}));
}

TEST(Dijkstra, SameGraphGivesTheSameResultOnEveryRun) {
    const WeightedGraph graph = classic();
    const ShortestPaths first = dijkstra(graph, 0).value();
    for (int run = 0; run < 5; ++run) {
        const ShortestPaths again = dijkstra(graph, 0).value();
        EXPECT_EQ(distances(again), distances(first));
        for (Node n = 0; n < 5; ++n) {
            EXPECT_EQ(again.path_to(n), first.path_to(n));
        }
    }
}

TEST(Dijkstra, RejectsASourceThatIsNotANode) {
    const WeightedGraph graph = classic();
    EXPECT_EQ(dijkstra(graph, -1).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(dijkstra(graph, 5).status().code(), StatusCode::InvalidArgument);
    const WeightedGraph empty = WeightedGraph::create(0).value();
    EXPECT_EQ(dijkstra(empty, 0).status().code(), StatusCode::InvalidArgument);
}

TEST(Dijkstra, ALargeSingleEdgeIsFineButASumThatOverflowsIsAnError) {
    constexpr PathLength kMax = std::numeric_limits<PathLength>::max();
    const WeightedGraph one = make_graph(2, {{0, 1, kMax}});
    EXPECT_EQ(dijkstra(one, 0).value().distance(1), Opt{kMax});

    const WeightedGraph two = make_graph(3, {{0, 1, kMax}, {1, 2, 1}});
    EXPECT_EQ(dijkstra(two, 0).status().code(), StatusCode::InvalidArgument);
}

TEST(Dijkstra, PathLengthsMatchTheEdgesAlongTheReportedPath) {
    std::mt19937_64 rng(11);
    for (int round = 0; round < 20; ++round) {
        const Node n = 2 + static_cast<Node>(rng() % 20);
        std::vector<E> edges;
        for (int i = 0; i < n * 3; ++i) {
            edges.push_back({static_cast<Node>(rng() % n), static_cast<Node>(rng() % n),
                             static_cast<PathLength>(rng() % 50)});
        }
        const WeightedGraph graph = make_graph(n, edges);
        const ShortestPaths paths = dijkstra(graph, 0).value();
        for (Node target = 0; target < n; ++target) {
            const auto path = paths.path_to(target);
            ASSERT_EQ(path.has_value(), paths.reachable(target));
            if (!path.has_value()) continue;
            PathLength total = 0;
            for (std::size_t i = 0; i + 1 < path->size(); ++i) {
                std::optional<PathLength> best;
                for (const auto& edge : graph.edges_from((*path)[i])) {
                    if (edge.to == (*path)[i + 1] && (!best || edge.weight < *best))
                        best = edge.weight;
                }
                ASSERT_TRUE(best.has_value());
                total += *best;
            }
            EXPECT_EQ(total, *paths.distance(target));
        }
    }
}

// ---- Floyd-Warshall ----

TEST(FloydWarshall, KnownGraphGivesKnownDistances) {
    const DistanceMatrix m = floyd_warshall(classic()).value();
    ASSERT_EQ(m.node_count(), 5U);
    const std::vector<Opt> from0{0, 8, 9, 5, 7};
    const std::vector<Opt> from4{7, 15, 6, 12, 0};  // 4->0 7, 4->2 6, 0->3 5 = 12, 0->3->1 = 15
    for (Node j = 0; j < 5; ++j) {
        EXPECT_EQ(m.distance(0, j), from0[static_cast<std::size_t>(j)]) << j;
        EXPECT_EQ(m.distance(4, j), from4[static_cast<std::size_t>(j)]) << j;
    }
}

TEST(FloydWarshall, DiagonalIsZero) {
    const DistanceMatrix m =
        floyd_warshall(make_graph(3, {{0, 1, 5}, {1, 0, 5}, {1, 1, 3}})).value();
    for (Node i = 0; i < 3; ++i) {
        EXPECT_EQ(m.distance(i, i), Opt{0});
    }
}

TEST(FloydWarshall, ReportsUnreachablePairsInOrder) {
    const DistanceMatrix m = floyd_warshall(make_graph(3, {{0, 1, 2}, {1, 2, 2}})).value();
    EXPECT_EQ(m.distance(0, 2), Opt{4});
    EXPECT_FALSE(m.distance(2, 0).has_value());
    const std::vector<NodePair> expected{{1, 0}, {2, 0}, {2, 1}};
    EXPECT_EQ(m.unreachable_pairs(), expected);
}

TEST(FloydWarshall, FullyConnectedGraphHasNoUnreachablePairs) {
    const DistanceMatrix m = floyd_warshall(make_graph(2, {{0, 1, 1}, {1, 0, 1}})).value();
    EXPECT_TRUE(m.unreachable_pairs().empty());
}

TEST(FloydWarshall, EmptyAndSingleNodeGraphs) {
    const DistanceMatrix none = floyd_warshall(WeightedGraph::create(0).value()).value();
    EXPECT_EQ(none.node_count(), 0U);
    EXPECT_TRUE(none.unreachable_pairs().empty());
    const DistanceMatrix one = floyd_warshall(WeightedGraph::create(1).value()).value();
    EXPECT_EQ(one.distance(0, 0), Opt{0});
}

TEST(FloydWarshall, UsesTheLightestParallelEdge) {
    const DistanceMatrix m = floyd_warshall(make_graph(2, {{0, 1, 9}, {0, 1, 2}})).value();
    EXPECT_EQ(m.distance(0, 1), Opt{2});
}

TEST(FloydWarshall, ASumThatOverflowsIsAnError) {
    constexpr PathLength kMax = std::numeric_limits<PathLength>::max();
    const WeightedGraph graph = make_graph(3, {{0, 1, kMax}, {1, 2, 1}});
    EXPECT_EQ(floyd_warshall(graph).status().code(), StatusCode::InvalidArgument);
}

TEST(ShortestPathAgreement, DijkstraFromEverySourceMatchesFloydWarshallOnRandomGraphs) {
    std::mt19937_64 rng(2024);
    for (int round = 0; round < 60; ++round) {
        const Node n = 1 + static_cast<Node>(rng() % 40);
        const std::size_t edge_count = rng() % (static_cast<std::size_t>(n) * 4 + 1);
        std::vector<E> edges;
        for (std::size_t i = 0; i < edge_count; ++i) {
            // Weight 0 included; sparse graphs leave many pairs unreachable.
            edges.push_back({static_cast<Node>(rng() % n), static_cast<Node>(rng() % n),
                             static_cast<PathLength>(rng() % 100)});
        }
        const WeightedGraph graph = make_graph(n, edges);
        const DistanceMatrix all = floyd_warshall(graph).value();
        std::vector<NodePair> unreachable_from_dijkstra;
        for (Node source = 0; source < n; ++source) {
            const ShortestPaths paths = dijkstra(graph, source).value();
            for (Node target = 0; target < n; ++target) {
                ASSERT_EQ(paths.distance(target), all.distance(source, target))
                    << "round " << round << " " << source << "->" << target;
                if (source != target && !paths.reachable(target)) {
                    unreachable_from_dijkstra.push_back({source, target});
                }
            }
        }
        EXPECT_EQ(all.unreachable_pairs(), unreachable_from_dijkstra) << "round " << round;
    }
}
