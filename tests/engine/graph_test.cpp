#include "cuecut/engine/graph.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

using cuecut::engine::DynamicBitset;
using cuecut::engine::Graph;
using cuecut::engine::Result;
using cuecut::engine::StatusCode;

namespace {

using Nodes = std::vector<Graph::Node>;
using Edge = std::pair<Graph::Node, Graph::Node>;

Graph make_graph(Graph::Node node_count, const std::vector<Edge>& edges) {
    Graph graph = Graph::create(node_count).value();
    for (const auto& [from, to] : edges) {
        const auto status = graph.add_edge(from, to);
        EXPECT_TRUE(status.ok()) << status.to_string();
    }
    return graph;
}

Nodes bfs_order(const Graph& graph, Graph::Node start) { return graph.bfs(start).value(); }
Nodes dfs_order(const Graph& graph, Graph::Node start) { return graph.dfs(start).value(); }

// The nodes whose bit is set, ascending.
Nodes members(const DynamicBitset& bits) {
    Nodes out;
    bits.for_each_set_bit([&out](std::size_t i) { out.push_back(static_cast<Graph::Node>(i)); });
    return out;
}

Nodes sorted_copy(Nodes nodes) {
    std::sort(nodes.begin(), nodes.end());
    return nodes;
}

}  // namespace

// ---- construction and counts ----------------------------------------------

TEST(Graph, StartsWithTheRequestedNodesAndNoEdges) {
    const Graph graph = Graph::create(4).value();
    EXPECT_EQ(graph.node_count(), 4U);
    EXPECT_EQ(graph.edge_count(), 0U);
    EXPECT_TRUE(graph.successors(2).empty());
    EXPECT_TRUE(graph.predecessors(2).empty());
}

TEST(Graph, RejectsANegativeNodeCount) {
    const Result<Graph> result = Graph::create(-1);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(Graph, AddNodeAppendsAndReturnsItsNumber) {
    Graph graph = Graph::create(2).value();
    EXPECT_EQ(graph.add_node(), 2);
    EXPECT_EQ(graph.add_node(), 3);
    EXPECT_EQ(graph.node_count(), 4U);
    EXPECT_TRUE(graph.add_edge(3, 0).ok());
    EXPECT_EQ(graph.predecessors(0), Nodes{3});
}

TEST(Graph, AddEdgeRecordsBothDirectionsInInsertionOrder) {
    const Graph graph = make_graph(4, {{0, 3}, {0, 1}, {2, 1}});
    EXPECT_EQ(graph.edge_count(), 3U);
    EXPECT_EQ(graph.successors(0), (Nodes{3, 1}));
    EXPECT_EQ(graph.predecessors(1), (Nodes{0, 2}));
    EXPECT_TRUE(graph.successors(1).empty());
}

TEST(Graph, RejectsEdgesToOrFromNodesThatDoNotExistAndChangesNothing) {
    Graph graph = make_graph(3, {{0, 1}});
    for (const Edge& bad : std::vector<Edge>{{3, 0}, {0, 3}, {-1, 0}, {0, -1}, {7, 9}}) {
        EXPECT_EQ(graph.add_edge(bad.first, bad.second).code(), StatusCode::InvalidArgument);
    }
    EXPECT_EQ(graph.edge_count(), 1U);
    EXPECT_EQ(graph.successors(0), Nodes{1});
}

TEST(Graph, ParallelEdgesAreKeptAndCounted) {
    const Graph graph = make_graph(2, {{0, 1}, {0, 1}});
    EXPECT_EQ(graph.edge_count(), 2U);
    EXPECT_EQ(graph.successors(0), (Nodes{1, 1}));
    EXPECT_EQ(graph.predecessors(1), (Nodes{0, 0}));
    // Traversals still visit each node once.
    EXPECT_EQ(bfs_order(graph, 0), (Nodes{0, 1}));
    EXPECT_EQ(dfs_order(graph, 0), (Nodes{0, 1}));
}

// ---- line ------------------------------------------------------------------

TEST(Graph, LineVisitsInChainOrderAndReachesDownstreamOnly) {
    const Graph graph = make_graph(4, {{0, 1}, {1, 2}, {2, 3}});
    EXPECT_EQ(bfs_order(graph, 0), (Nodes{0, 1, 2, 3}));
    EXPECT_EQ(dfs_order(graph, 0), (Nodes{0, 1, 2, 3}));
    EXPECT_EQ(bfs_order(graph, 2), (Nodes{2, 3}));
    EXPECT_EQ(members(graph.reachable_from(1).value()), (Nodes{1, 2, 3}));
    EXPECT_EQ(graph.predecessors(3), Nodes{2});
}

// ---- tree ------------------------------------------------------------------

TEST(Graph, TreeBfsGoesLevelByLevelAndDfsGoesDeepFirst) {
    //         0
    //       /   \.
    //      1     2
    //     / \   / \.
    //    3   4 5   6
    const Graph graph = make_graph(7, {{0, 1}, {0, 2}, {1, 3}, {1, 4}, {2, 5}, {2, 6}});
    EXPECT_EQ(bfs_order(graph, 0), (Nodes{0, 1, 2, 3, 4, 5, 6}));
    EXPECT_EQ(dfs_order(graph, 0), (Nodes{0, 1, 3, 4, 2, 5, 6}));
    EXPECT_EQ(members(graph.reachable_from(2).value()), (Nodes{2, 5, 6}));
}

// ---- diamond DAG -----------------------------------------------------------

TEST(Graph, DiamondVisitsTheJoinNodeOnce) {
    //   0 -> 1 -> 3
    //   0 -> 2 -> 3
    const Graph graph = make_graph(4, {{0, 1}, {0, 2}, {1, 3}, {2, 3}});
    EXPECT_EQ(bfs_order(graph, 0), (Nodes{0, 1, 2, 3}));
    EXPECT_EQ(dfs_order(graph, 0), (Nodes{0, 1, 3, 2}));
    EXPECT_EQ(graph.predecessors(3), (Nodes{1, 2}));
    EXPECT_EQ(members(graph.reachable_from(0).value()), (Nodes{0, 1, 2, 3}));
    EXPECT_EQ(members(graph.reachable_from(1).value()), (Nodes{1, 3}));  // not the sibling 2
}

// ---- cycles and self-loops -------------------------------------------------

TEST(Graph, CyclicGraphTerminatesAndVisitsEachNodeOnce) {
    // 0 -> 1 -> 2 -> 0, and a tail 2 -> 3.
    const Graph graph = make_graph(4, {{0, 1}, {1, 2}, {2, 0}, {2, 3}});
    EXPECT_EQ(bfs_order(graph, 0), (Nodes{0, 1, 2, 3}));
    EXPECT_EQ(dfs_order(graph, 0), (Nodes{0, 1, 2, 3}));
    // From inside the cycle every cycle node is reachable, from the tail only itself.
    EXPECT_EQ(members(graph.reachable_from(2).value()), (Nodes{0, 1, 2, 3}));
    EXPECT_EQ(members(graph.reachable_from(3).value()), Nodes{3});
}

TEST(Graph, SelfLoopIsAnEdgeButNotAReVisit) {
    const Graph graph = make_graph(2, {{0, 0}, {0, 1}});
    EXPECT_EQ(graph.edge_count(), 2U);
    EXPECT_EQ(graph.successors(0), (Nodes{0, 1}));
    EXPECT_EQ(graph.predecessors(0), Nodes{0});
    EXPECT_EQ(bfs_order(graph, 0), (Nodes{0, 1}));
    EXPECT_EQ(dfs_order(graph, 0), (Nodes{0, 1}));
    EXPECT_EQ(members(graph.reachable_from(0).value()), (Nodes{0, 1}));
}

TEST(Graph, ALoneSelfLoopReachesOnlyItself) {
    const Graph graph = make_graph(1, {{0, 0}});
    EXPECT_EQ(bfs_order(graph, 0), Nodes{0});
    EXPECT_EQ(dfs_order(graph, 0), Nodes{0});
    EXPECT_EQ(members(graph.reachable_from(0).value()), Nodes{0});
}

// ---- disconnected components -----------------------------------------------

TEST(Graph, TraversalsStayInsideTheStartsComponent) {
    // Component A: 0 -> 1 -> 2.  Component B: 3 -> 4.  Node 5 is isolated.
    const Graph graph = make_graph(6, {{0, 1}, {1, 2}, {3, 4}});
    EXPECT_EQ(bfs_order(graph, 0), (Nodes{0, 1, 2}));
    EXPECT_EQ(dfs_order(graph, 3), (Nodes{3, 4}));
    EXPECT_EQ(bfs_order(graph, 5), Nodes{5});
    const DynamicBitset reach = graph.reachable_from(0).value();
    EXPECT_EQ(reach.size(), 6U);
    EXPECT_EQ(members(reach), (Nodes{0, 1, 2}));
}

// ---- visitor and order -----------------------------------------------------

TEST(Graph, VisitorSeesNodesInTheReturnedOrder) {
    const Graph graph = make_graph(7, {{0, 1}, {0, 2}, {1, 3}, {1, 4}, {2, 5}, {2, 6}});
    Nodes seen_bfs;
    Nodes seen_dfs;
    const Nodes returned_bfs =
        graph.bfs(0, [&seen_bfs](Graph::Node n) { seen_bfs.push_back(n); }).value();
    const Nodes returned_dfs =
        graph.dfs(0, [&seen_dfs](Graph::Node n) { seen_dfs.push_back(n); }).value();
    EXPECT_EQ(seen_bfs, returned_bfs);
    EXPECT_EQ(seen_dfs, returned_dfs);
}

TEST(Graph, TraversalIsDeterministic) {
    const Graph graph = make_graph(5, {{0, 3}, {0, 1}, {3, 2}, {1, 2}, {2, 4}});
    EXPECT_EQ(bfs_order(graph, 0), bfs_order(graph, 0));
    EXPECT_EQ(dfs_order(graph, 0), dfs_order(graph, 0));
    // Edge order, not node number, decides: 3 was added before 1.
    EXPECT_EQ(bfs_order(graph, 0), (Nodes{0, 3, 1, 2, 4}));
    EXPECT_EQ(dfs_order(graph, 0), (Nodes{0, 3, 2, 4, 1}));
}

// ---- errors and edges of the domain ------------------------------------------

TEST(Graph, TraversalsRejectAStartThatIsNotANode) {
    const Graph graph = make_graph(3, {{0, 1}});
    for (const Graph::Node bad : {-1, 3, 100}) {
        EXPECT_EQ(graph.bfs(bad).status().code(), StatusCode::InvalidArgument);
        EXPECT_EQ(graph.dfs(bad).status().code(), StatusCode::InvalidArgument);
        EXPECT_EQ(graph.reachable_from(bad).status().code(), StatusCode::InvalidArgument);
    }
}

TEST(Graph, EmptyGraphHasNoValidStart) {
    const Graph graph = Graph::create(0).value();
    EXPECT_EQ(graph.node_count(), 0U);
    EXPECT_EQ(graph.bfs(0).status().code(), StatusCode::InvalidArgument);
}

TEST(GraphDeathTest, SuccessorsAndPredecessorsTerminateOnANodeThatDoesNotExist) {
    const Graph graph = make_graph(2, {});
    EXPECT_DEATH(static_cast<void>(graph.successors(2)), "");
    EXPECT_DEATH(static_cast<void>(graph.predecessors(-1)), "");
}

// ---- larger graphs ---------------------------------------------------------

TEST(Graph, LongChainDoesNotOverflowTheStack) {
    constexpr Graph::Node kNodes = 100000;
    Graph graph = Graph::create(kNodes).value();
    for (Graph::Node i = 0; i + 1 < kNodes; ++i) {
        ASSERT_TRUE(graph.add_edge(i, i + 1).ok());
    }
    const Nodes order = dfs_order(graph, 0);
    ASSERT_EQ(order.size(), static_cast<std::size_t>(kNodes));
    EXPECT_EQ(order.front(), 0);
    EXPECT_EQ(order.back(), kNodes - 1);
    EXPECT_EQ(graph.reachable_from(0).value().count(), static_cast<std::size_t>(kNodes));
}

// Independent reference for reachability: a plain worklist over a copy of the edges.
std::vector<bool> reference_reachable(Graph::Node node_count, const std::vector<Edge>& edges,
                                      Graph::Node start) {
    std::vector<std::vector<Graph::Node>> adjacency(static_cast<std::size_t>(node_count));
    for (const auto& [from, to] : edges) {
        adjacency[static_cast<std::size_t>(from)].push_back(to);
    }
    std::vector<bool> seen(static_cast<std::size_t>(node_count), false);
    std::vector<Graph::Node> work{start};
    seen[static_cast<std::size_t>(start)] = true;
    while (!work.empty()) {
        const Graph::Node node = work.back();
        work.pop_back();
        for (const Graph::Node next : adjacency[static_cast<std::size_t>(node)]) {
            if (!seen[static_cast<std::size_t>(next)]) {
                seen[static_cast<std::size_t>(next)] = true;
                work.push_back(next);
            }
        }
    }
    return seen;
}

// bfs, dfs and reachable_from from `start` against the reference, as one result.
::testing::AssertionResult agrees_with_reference(const Graph& graph, const std::vector<Edge>& edges,
                                                 Graph::Node start) {
    const auto node_count = static_cast<Graph::Node>(graph.node_count());
    const Nodes bfs = bfs_order(graph, start);
    const Nodes dfs = dfs_order(graph, start);
    const DynamicBitset reach = graph.reachable_from(start).value();
    const std::vector<bool> expected = reference_reachable(node_count, edges, start);

    std::size_t expected_count = 0;
    Nodes expected_members;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (expected[i]) {
            ++expected_count;
            expected_members.push_back(static_cast<Graph::Node>(i));
        }
    }
    if (bfs.front() != start || dfs.front() != start) {
        return ::testing::AssertionFailure() << "a traversal did not start at the start node";
    }
    // Each order is a permutation of the reachable set: right members, no repeats.
    if (sorted_copy(bfs) != expected_members || sorted_copy(dfs) != expected_members) {
        return ::testing::AssertionFailure() << "bfs or dfs visited the wrong set";
    }
    if (bfs.size() != expected_count || dfs.size() != expected_count) {
        return ::testing::AssertionFailure() << "bfs or dfs visited a node twice";
    }
    if (members(reach) != expected_members) {
        return ::testing::AssertionFailure() << "reachable_from disagrees with the reference";
    }
    return ::testing::AssertionSuccess();
}

TEST(Graph, LargeRandomGraphAgreesAcrossBfsDfsAndReachableFrom) {
    // 100000 edges over 20000 nodes: average out-degree 5, so a large part of the
    // graph is one reachable blob, with cycles, self-loops and parallel edges.
    // Fixed seed (ADR 0004); raw generator output reduced with a modulo.
    constexpr Graph::Node kNodes = 20000;
    constexpr std::size_t kEdges = 100000;
    std::mt19937_64 engine(7);
    std::vector<Edge> edges;
    edges.reserve(kEdges);
    for (std::size_t i = 0; i < kEdges; ++i) {
        edges.emplace_back(static_cast<Graph::Node>(engine() % kNodes),
                           static_cast<Graph::Node>(engine() % kNodes));
    }
    const Graph graph = make_graph(kNodes, edges);
    ASSERT_EQ(graph.edge_count(), kEdges);

    for (const Graph::Node start : {0, 1, 12345, kNodes - 1}) {
        EXPECT_TRUE(agrees_with_reference(graph, edges, start)) << "start " << start;
    }
}

TEST(Graph, RandomSparseGraphsWithSmallReachableSetsAgreeWithTheReference) {
    // About 0.6 edges per node: mostly small tree-like pieces, so the reachable set
    // is often tiny or just the start node.
    constexpr Graph::Node kNodes = 5000;
    std::mt19937_64 engine(11);
    std::vector<Edge> edges;
    edges.reserve(3000);
    for (int i = 0; i < 3000; ++i) {
        edges.emplace_back(static_cast<Graph::Node>(engine() % kNodes),
                           static_cast<Graph::Node>(engine() % kNodes));
    }
    const Graph graph = make_graph(kNodes, edges);
    for (Graph::Node start = 0; start < kNodes; start += 97) {
        ASSERT_TRUE(agrees_with_reference(graph, edges, start)) << "start " << start;
    }
}
