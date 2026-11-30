#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/graph.hpp"

using cuecut::engine::CycleReport;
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

bool has_edge(const Graph& graph, Graph::Node from, Graph::Node to) {
    const Nodes& out = graph.successors(from);
    return std::find(out.begin(), out.end(), to) != out.end();
}

// `order` lists every node once and every edge goes from an earlier to a later node.
::testing::AssertionResult is_topological_order(const Graph& graph, const Nodes& order) {
    if (order.size() != graph.node_count()) {
        return ::testing::AssertionFailure() << "order has " << order.size() << " nodes";
    }
    std::vector<std::size_t> position(graph.node_count(), graph.node_count());
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto node = static_cast<std::size_t>(order[i]);
        if (position[node] != graph.node_count()) {
            return ::testing::AssertionFailure() << "node " << node << " appears twice";
        }
        position[node] = i;
    }
    for (std::size_t from = 0; from < graph.node_count(); ++from) {
        for (const Graph::Node to : graph.successors(static_cast<Graph::Node>(from))) {
            if (position[from] >= position[static_cast<std::size_t>(to)]) {
                return ::testing::AssertionFailure()
                       << "edge " << from << " -> " << to << " goes backward";
            }
        }
    }
    return ::testing::AssertionSuccess();
}

// `cycle` is a real closed path: each node has an edge to the next, the last to the first.
::testing::AssertionResult is_cycle(const Graph& graph, const Nodes& cycle) {
    if (cycle.empty()) {
        return ::testing::AssertionFailure() << "cycle is empty";
    }
    for (std::size_t i = 0; i < cycle.size(); ++i) {
        const Graph::Node from = cycle[i];
        const Graph::Node to = cycle[(i + 1) % cycle.size()];
        if (!has_edge(graph, from, to)) {
            return ::testing::AssertionFailure() << "no edge " << from << " -> " << to;
        }
    }
    return ::testing::AssertionSuccess();
}

bool all_in(const Nodes& inner, const Nodes& outer) {
    return std::all_of(inner.begin(), inner.end(), [&outer](Graph::Node node) {
        return std::binary_search(outer.begin(), outer.end(), node);
    });
}

// Reference: repeatedly take the smallest node with no unplaced predecessor. O(n^2),
// so small graphs only. Returns false when it gets stuck (a cycle).
bool reference_order(Graph::Node count, const std::vector<Edge>& edges, Nodes& out) {
    std::vector<bool> placed(static_cast<std::size_t>(count), false);
    out.clear();
    for (Graph::Node step = 0; step < count; ++step) {
        bool found = false;
        for (Graph::Node node = 0; node < count && !found; ++node) {
            if (placed[static_cast<std::size_t>(node)]) {
                continue;
            }
            const bool ready = std::none_of(edges.begin(), edges.end(), [&](const Edge& edge) {
                return edge.second == node && !placed[static_cast<std::size_t>(edge.first)];
            });
            if (ready) {
                placed[static_cast<std::size_t>(node)] = true;
                out.push_back(node);
                found = true;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

// A random DAG: nodes get a random rank and every edge goes from a lower rank to a
// higher one, so node numbers say nothing about the order. May repeat edges.
std::vector<Edge> random_dag_edges(std::mt19937_64& engine, Graph::Node nodes, std::size_t edges) {
    Nodes rank(static_cast<std::size_t>(nodes));
    std::iota(rank.begin(), rank.end(), 0);
    std::shuffle(rank.begin(), rank.end(), engine);  // test-only: not engine code (ADR 0004)
    std::vector<Edge> out;
    out.reserve(edges);
    while (out.size() < edges) {
        const auto a = static_cast<Graph::Node>(engine() % static_cast<std::uint64_t>(nodes));
        const auto b = static_cast<Graph::Node>(engine() % static_cast<std::uint64_t>(nodes));
        if (rank[static_cast<std::size_t>(a)] < rank[static_cast<std::size_t>(b)]) {
            out.emplace_back(a, b);
        } else if (rank[static_cast<std::size_t>(b)] < rank[static_cast<std::size_t>(a)]) {
            out.emplace_back(b, a);
        }
    }
    return out;
}

std::size_t times(Graph::Node nodes, std::size_t factor) {
    return static_cast<std::size_t>(nodes) * factor;
}

// A random DAG of `nodes` nodes sorts into an order with every edge forward, and
// find_cycles agrees there is no cycle.
::testing::AssertionResult dag_sorts_correctly(std::mt19937_64& engine, Graph::Node nodes) {
    const Graph graph = make_graph(nodes, random_dag_edges(engine, nodes, times(nodes, 3)));
    const Result<Nodes> order = graph.topological_sort();
    if (!order.ok()) {
        return ::testing::AssertionFailure() << "sort failed: " << order.status().to_string();
    }
    if (!is_topological_order(graph, order.value())) {
        return is_topological_order(graph, order.value());
    }
    if (!graph.find_cycles().acyclic()) {
        return ::testing::AssertionFailure() << "find_cycles found a cycle in a DAG";
    }
    return ::testing::AssertionSuccess();
}

// A random DAG plus one reversed edge has a cycle; the report must describe a real one.
::testing::AssertionResult back_edge_graph_reports_a_valid_cycle(std::mt19937_64& engine) {
    const auto nodes = static_cast<Graph::Node>(3 + engine() % 40);
    std::vector<Edge> edges = random_dag_edges(engine, nodes, times(nodes, 3));
    // Close a loop on an existing edge: u -> v exists, so add v -> u.
    const Edge picked = edges[engine() % edges.size()];
    edges.emplace_back(picked.second, picked.first);
    const Graph graph = make_graph(nodes, edges);

    const CycleReport report = graph.find_cycles();
    if (report.acyclic()) {
        return ::testing::AssertionFailure() << "no cycle found";
    }
    if (!is_cycle(graph, report.cycle) || !all_in(report.cycle, report.remaining)) {
        return ::testing::AssertionFailure() << "cycle is not a real cycle among the remaining";
    }
    if (!std::is_sorted(report.remaining.begin(), report.remaining.end())) {
        return ::testing::AssertionFailure() << "remaining is not ascending";
    }
    if (graph.topological_sort().ok()) {
        return ::testing::AssertionFailure() << "sort succeeded on a cyclic graph";
    }
    return ::testing::AssertionSuccess();
}

// A random graph (cyclic or not): sort succeeds exactly when the reference does, and
// then gives the same smallest-first order.
::testing::AssertionResult sort_agrees_with_reference(std::mt19937_64& engine) {
    const auto nodes = static_cast<Graph::Node>(2 + engine() % 12);
    std::vector<Edge> edges;
    const std::size_t edge_count = engine() % times(nodes, 2);
    for (std::size_t i = 0; i < edge_count; ++i) {
        edges.emplace_back(static_cast<Graph::Node>(engine() % static_cast<std::uint64_t>(nodes)),
                           static_cast<Graph::Node>(engine() % static_cast<std::uint64_t>(nodes)));
    }
    const Graph graph = make_graph(nodes, edges);
    Nodes expected;
    const bool acyclic = reference_order(nodes, edges, expected);
    const Result<Nodes> order = graph.topological_sort();
    if (order.ok() != acyclic || graph.find_cycles().acyclic() != acyclic) {
        return ::testing::AssertionFailure() << "disagrees with the reference about a cycle";
    }
    if (acyclic && order.value() != expected) {
        return ::testing::AssertionFailure() << "order differs from the smallest-first reference";
    }
    return ::testing::AssertionSuccess();
}

}  // namespace

// ---- acyclic ---------------------------------------------------------------

TEST(GraphTopologicalSort, EmptyGraphHasAnEmptyOrderAndNoCycle) {
    const Graph graph = Graph::create(0).value();
    const Result<Nodes> order = graph.topological_sort();
    ASSERT_TRUE(order.ok());
    EXPECT_TRUE(order.value().empty());
    const CycleReport report = graph.find_cycles();
    EXPECT_TRUE(report.acyclic());
    EXPECT_TRUE(report.remaining.empty());
    EXPECT_TRUE(report.cycle.empty());
}

TEST(GraphTopologicalSort, SingleNodeAndIsolatedNodesComeOutInIndexOrder) {
    EXPECT_EQ(make_graph(1, {}).topological_sort().value(), Nodes{0});
    EXPECT_EQ(make_graph(4, {}).topological_sort().value(), (Nodes{0, 1, 2, 3}));
}

TEST(GraphTopologicalSort, LineIsInChainOrderWhateverTheNumbers) {
    // 3 -> 1 -> 0 -> 2
    const Graph graph = make_graph(4, {{3, 1}, {1, 0}, {0, 2}});
    EXPECT_EQ(graph.topological_sort().value(), (Nodes{3, 1, 0, 2}));
}

TEST(GraphTopologicalSort, TiesGoToTheSmallestNodeNumber) {
    // Sources 1 and 2 (and 4); 2 -> 0, 4 -> 3. The smallest available node always
    // goes next: 1, 2 (then 0 is free but 3 needs 4), 0, 4, 3.
    const Graph graph = make_graph(5, {{2, 0}, {4, 3}});
    EXPECT_EQ(graph.topological_sort().value(), (Nodes{1, 2, 0, 4, 3}));
}

TEST(GraphTopologicalSort, DiamondPutsTheJoinLast) {
    const Graph graph = make_graph(4, {{0, 1}, {0, 2}, {1, 3}, {2, 3}});
    EXPECT_EQ(graph.topological_sort().value(), (Nodes{0, 1, 2, 3}));
}

TEST(GraphTopologicalSort, ParallelEdgesDoNotBlockTheirTarget) {
    const Graph graph = make_graph(2, {{0, 1}, {0, 1}, {0, 1}});
    EXPECT_EQ(graph.topological_sort().value(), (Nodes{0, 1}));
}

TEST(GraphTopologicalSort, RandomDagsGetAnOrderWithEveryEdgeForward) {
    std::mt19937_64 engine(21);
    for (const Graph::Node nodes : {2, 3, 10, 50, 300}) {
        for (int round = 0; round < 10; ++round) {
            EXPECT_TRUE(dag_sorts_correctly(engine, nodes))
                << "nodes " << nodes << ", round " << round;
        }
    }
}

TEST(GraphTopologicalSort, RandomDagsMatchTheSmallestFirstReference) {
    std::mt19937_64 engine(22);
    for (int round = 0; round < 40; ++round) {
        const auto nodes = static_cast<Graph::Node>(2 + engine() % 14);
        const std::vector<Edge> edges = random_dag_edges(engine, nodes, times(nodes, 2));
        Nodes expected;
        ASSERT_TRUE(reference_order(nodes, edges, expected));
        EXPECT_EQ(make_graph(nodes, edges).topological_sort().value(), expected)
            << "round " << round;
    }
}

TEST(GraphTopologicalSort, LargeRandomDagWithAHundredThousandEdges) {
    std::mt19937_64 engine(23);
    constexpr Graph::Node kNodes = 20000;
    const Graph graph = make_graph(kNodes, random_dag_edges(engine, kNodes, 100000));
    const Result<Nodes> order = graph.topological_sort();
    ASSERT_TRUE(order.ok());
    EXPECT_TRUE(is_topological_order(graph, order.value()));
}

TEST(GraphTopologicalSort, LongChainIsSortedAndAReversedChainToo) {
    constexpr Graph::Node kNodes = 100000;
    std::vector<Edge> up_edges;
    std::vector<Edge> down_edges;
    for (Graph::Node i = 0; i + 1 < kNodes; ++i) {
        up_edges.emplace_back(i, i + 1);
        down_edges.emplace_back(i + 1, i);
    }
    const Nodes up = make_graph(kNodes, up_edges).topological_sort().value();
    const Nodes down = make_graph(kNodes, down_edges).topological_sort().value();
    EXPECT_EQ(up.front(), 0);
    EXPECT_EQ(up.back(), kNodes - 1);
    EXPECT_EQ(down.front(), kNodes - 1);
    EXPECT_EQ(down.back(), 0);
}

// ---- cycles ----------------------------------------------------------------

TEST(GraphTopologicalSort, OneCycleIsAnInfeasibleErrorNamingTheCycle) {
    // 5 -> 0 -> 1 -> 2 -> 0 (cycle), 2 -> 4 (behind the cycle), 3 alone.
    const Graph graph = make_graph(6, {{5, 0}, {0, 1}, {1, 2}, {2, 0}, {2, 4}});
    const Result<Nodes> order = graph.topological_sort();
    ASSERT_FALSE(order.ok());
    EXPECT_EQ(order.status().code(), StatusCode::Infeasible);
    const std::string context = order.status().context().value_or("");
    EXPECT_NE(context.find("0 -> 1 -> 2 -> 0"), std::string::npos) << context;
    EXPECT_NE(context.find("0, 1, 2, 4"), std::string::npos) << context;  // 3 and 5 were placed
}

TEST(GraphTopologicalSort, OneCycleReportListsRemainingNodesAndAConcreteCycle) {
    const Graph graph = make_graph(6, {{5, 0}, {0, 1}, {1, 2}, {2, 0}, {2, 4}});
    const CycleReport report = graph.find_cycles();
    EXPECT_FALSE(report.acyclic());
    // 4 is only behind the cycle: it is left over but not on it.
    EXPECT_EQ(report.remaining, (Nodes{0, 1, 2, 4}));
    EXPECT_EQ(report.cycle, (Nodes{0, 1, 2}));
    EXPECT_TRUE(is_cycle(graph, report.cycle));
}

TEST(GraphTopologicalSort, MultipleCyclesAreAllLeftOverAndOneIsReported) {
    // Two separate cycles {0,1} and {2,3,4}, plus a free node 5.
    const Graph graph = make_graph(6, {{0, 1}, {1, 0}, {2, 3}, {3, 4}, {4, 2}});
    const CycleReport report = graph.find_cycles();
    EXPECT_EQ(report.remaining, (Nodes{0, 1, 2, 3, 4}));
    EXPECT_TRUE(is_cycle(graph, report.cycle));
    EXPECT_TRUE(all_in(report.cycle, report.remaining));
    EXPECT_FALSE(graph.topological_sort().ok());
}

TEST(GraphTopologicalSort, TwoCyclesSharingANodeStillGiveOneValidCycle) {
    // 0 -> 1 -> 0 and 1 -> 2 -> 1.
    const Graph graph = make_graph(3, {{0, 1}, {1, 0}, {1, 2}, {2, 1}});
    const CycleReport report = graph.find_cycles();
    EXPECT_EQ(report.remaining, (Nodes{0, 1, 2}));
    EXPECT_TRUE(is_cycle(graph, report.cycle));
}

TEST(GraphTopologicalSort, SelfLoopIsACycleOfOneNode) {
    const Graph graph = make_graph(3, {{0, 1}, {1, 1}});
    const CycleReport report = graph.find_cycles();
    EXPECT_EQ(report.cycle, Nodes{1});
    EXPECT_EQ(report.remaining, Nodes{1});
    EXPECT_TRUE(is_cycle(graph, report.cycle));
    EXPECT_EQ(graph.topological_sort().status().code(), StatusCode::Infeasible);
}

TEST(GraphTopologicalSort, CycleFoundEvenWhenTheSmallestRemainingNodeIsOnlyBehindIt) {
    // 3 -> 4 -> 5 -> 3, and 3 -> 0: node 0 is the smallest left over but has no
    // way back, so the search has to go on to the next start.
    const Graph graph = make_graph(6, {{3, 4}, {4, 5}, {5, 3}, {3, 0}});
    const CycleReport report = graph.find_cycles();
    EXPECT_EQ(report.remaining, (Nodes{0, 3, 4, 5}));
    EXPECT_TRUE(is_cycle(graph, report.cycle));
    EXPECT_TRUE(all_in(report.cycle, report.remaining));
}

TEST(GraphTopologicalSort, LongErrorContextIsCutShort) {
    // A cycle of 100 nodes: the context names the cycle but lists only some nodes.
    Graph graph = Graph::create(100).value();
    for (Graph::Node i = 0; i < 100; ++i) {
        ASSERT_TRUE(graph.add_edge(i, (i + 1) % 100).ok());
    }
    const std::string context = graph.topological_sort().status().context().value_or("");
    EXPECT_NE(context.find("more)"), std::string::npos) << context;
    EXPECT_LT(context.size(), 1000U);
    // find_cycles has them all.
    EXPECT_EQ(graph.find_cycles().remaining.size(), 100U);
}

TEST(GraphTopologicalSort, RandomGraphsWithBackEdgesReportValidCycles) {
    std::mt19937_64 engine(24);
    for (int round = 0; round < 60; ++round) {
        EXPECT_TRUE(back_edge_graph_reports_a_valid_cycle(engine)) << "round " << round;
    }
}

TEST(GraphTopologicalSort, SortSucceedsExactlyWhenThereIsNoCycle) {
    std::mt19937_64 engine(25);
    for (int round = 0; round < 100; ++round) {
        EXPECT_TRUE(sort_agrees_with_reference(engine)) << "round " << round;
    }
}

// ---- determinism -----------------------------------------------------------

TEST(GraphTopologicalSort, SameGraphGivesTheSameResultOnEveryRun) {
    std::mt19937_64 engine(26);
    const Graph graph = make_graph(200, random_dag_edges(engine, 200, 600));
    const Nodes first = graph.topological_sort().value();
    for (int run = 0; run < 5; ++run) {
        EXPECT_EQ(graph.topological_sort().value(), first);
    }
    const Graph cyclic = make_graph(6, {{5, 0}, {0, 1}, {1, 2}, {2, 0}, {2, 4}});
    const CycleReport first_report = cyclic.find_cycles();
    for (int run = 0; run < 5; ++run) {
        const CycleReport again = cyclic.find_cycles();
        EXPECT_EQ(again.remaining, first_report.remaining);
        EXPECT_EQ(again.cycle, first_report.cycle);
    }
}

TEST(GraphTopologicalSort, OrderDoesNotDependOnTheOrderEdgesWereAdded) {
    std::mt19937_64 engine(27);
    std::vector<Edge> edges = random_dag_edges(engine, 100, 400);
    const Nodes expected = make_graph(100, edges).topological_sort().value();
    for (int shuffle = 0; shuffle < 5; ++shuffle) {
        std::shuffle(edges.begin(), edges.end(), engine);
        EXPECT_EQ(make_graph(100, edges).topological_sort().value(), expected);
    }
}
