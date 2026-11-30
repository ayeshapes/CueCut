#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "cuecut/engine/result.hpp"
#include "cuecut/engine/travel_matrix.hpp"

namespace cuecut::engine {

// Path lengths are integers (minutes or minor units of money): never floating point.
using PathLength = std::int64_t;

// A directed graph over the nodes 0..node_count()-1 whose edges carry a non-negative integer
// weight. Parallel edges and self-loops are allowed (the shortest-path algorithms use the
// lightest parallel edge and ignore self-loops, which can never shorten a path).
class WeightedGraph {
public:
    using Node = std::int32_t;

    struct Edge {
        Node to = 0;
        PathLength weight = 0;
    };

    // InvalidArgument when node_count is negative.
    [[nodiscard]] static Result<WeightedGraph> create(Node node_count) noexcept;

    [[nodiscard]] std::size_t node_count() const noexcept { return out_.size(); }
    [[nodiscard]] std::size_t edge_count() const noexcept { return edge_count_; }
    [[nodiscard]] bool has_node(Node node) const noexcept {
        return node >= 0 && static_cast<std::size_t>(node) < out_.size();
    }

    // Adds from -> to. InvalidArgument, leaving the graph unchanged, when a node is not in
    // 0..node_count()-1 or the weight is negative.
    [[nodiscard]] Status add_edge(Node from, Node to, PathLength weight) noexcept;

    // Edges leaving `node`, in the order they were added. Precondition: has_node(node);
    // anything else terminates (errors.md rule 6).
    [[nodiscard]] const std::vector<Edge>& edges_from(Node node) const noexcept;

private:
    explicit WeightedGraph(Node node_count);

    std::vector<std::vector<Edge>> out_;
    std::size_t edge_count_ = 0;
};

// An ordered pair of nodes with no path from `from` to `to`.
struct NodePair {
    WeightedGraph::Node from = 0;
    WeightedGraph::Node to = 0;
    friend constexpr bool operator==(const NodePair&, const NodePair&) noexcept = default;
};

// Shortest distances from one source, from `dijkstra`.
class ShortestPaths {
public:
    using Node = WeightedGraph::Node;

    [[nodiscard]] Node source() const noexcept { return source_; }
    [[nodiscard]] std::size_t node_count() const noexcept { return distance_.size(); }

    // Length of a shortest path source -> node; 0 for the source itself; nullopt when
    // unreachable (never 0 or a sentinel). Precondition: 0 <= node < node_count().
    [[nodiscard]] std::optional<PathLength> distance(Node node) const noexcept;
    [[nodiscard]] bool reachable(Node node) const noexcept { return distance(node).has_value(); }

    // One shortest path source, ..., node (both ends included); {source} for the source;
    // nullopt when unreachable. Among equal-length paths the one reported is fixed for a
    // given graph and edge order (see shortest-paths.md).
    [[nodiscard]] std::optional<std::vector<Node>> path_to(Node node) const;

    // Nodes with no path from the source, ascending.
    [[nodiscard]] std::vector<Node> unreachable() const;

private:
    friend Result<ShortestPaths> dijkstra(const WeightedGraph&, WeightedGraph::Node) noexcept;

    Node source_ = 0;
    std::vector<std::optional<PathLength>> distance_;
    std::vector<Node> parent_;  // -1 for the source and for unreachable nodes
};

// All-pairs shortest distances, from `floyd_warshall`. Dense: node_count squared entries.
class DistanceMatrix {
public:
    using Node = WeightedGraph::Node;

    [[nodiscard]] std::size_t node_count() const noexcept { return count_; }

    // Shortest length from -> to; 0 on the diagonal; nullopt when unreachable.
    // Precondition: both nodes in 0..node_count()-1.
    [[nodiscard]] std::optional<PathLength> distance(Node from, Node to) const noexcept;
    [[nodiscard]] bool reachable(Node from, Node to) const noexcept {
        return distance(from, to).has_value();
    }

    // Every ordered pair (from != to) with no path, sorted by from then to.
    [[nodiscard]] std::vector<NodePair> unreachable_pairs() const;

private:
    friend Result<DistanceMatrix> floyd_warshall(const WeightedGraph&) noexcept;

    std::size_t count_ = 0;
    std::vector<std::optional<PathLength>> dist_;  // row-major
};

// Single-source shortest paths with a binary heap, O((V + E) log V). Weights are non-negative
// by construction. InvalidArgument when `source` is not a node, or when a path length would
// not fit in int64 (never wraps around).
[[nodiscard]] Result<ShortestPaths> dijkstra(const WeightedGraph& graph,
                                             WeightedGraph::Node source) noexcept;

// All-pairs shortest paths, O(V^3). Same errors as dijkstra for overflow.
[[nodiscard]] Result<DistanceMatrix> floyd_warshall(const WeightedGraph& graph) noexcept;

// The travel matrix closed under shortest paths: for every pair, the leg is the cheapest way
// of getting there, possibly through other locations, so that
//     leg(a, c) <= leg(a, b) + leg(b, c)   for duration and for cost, separately.
//
// Duration and cost are closed INDEPENDENTLY: the closed duration of a pair is the shortest
// total duration over all routes, and the closed cost is the cheapest total cost over all
// routes, and these may be two different routes. The pair {duration, cost} of a closed leg
// therefore need not be achievable by one route (the quickest route can cost more than the
// closed cost). That is the point for a scheduler that needs a lower bound on each; it is not
// a quote for a trip.
//
// Stated legs are only ever improved, never worsened. A pair with no route at all stays
// MISSING in the result (it is not zero): list them with missing_pairs(), the same way as for
// any TravelMatrix. InvalidArgument when a closed duration does not fit in int32 or a closed
// cost in int64.
[[nodiscard]] Result<TravelMatrix> travel_closure(const TravelMatrix& matrix) noexcept;

// True when no stated pair can be improved through a third location and every pair that has a
// route is stated, i.e. `matrix` equals its own closure. Pairs with no route may stay missing.
[[nodiscard]] bool satisfies_triangle_inequality(const TravelMatrix& matrix) noexcept;

}  // namespace cuecut::engine
