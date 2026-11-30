#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "cuecut/engine/dynamic_bitset.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// What is left of a graph after Kahn's algorithm removes everything it can, and
// one concrete cycle inside it (see Graph::find_cycles).
struct CycleReport {
    // Nodes Kahn's algorithm could not place, ascending: the nodes on a cycle
    // AND the nodes only reachable through one (downstream of a cycle). Empty
    // exactly when the graph is acyclic.
    std::vector<std::int32_t> remaining;
    // One cycle as a closed path v0, v1, ..., vk-1: there is an edge vi -> vi+1
    // and an edge vk-1 -> v0 (a self-loop is the single node {v}). Every node is
    // in `remaining`. Empty exactly when the graph is acyclic.
    std::vector<std::int32_t> cycle;

    [[nodiscard]] bool acyclic() const noexcept { return remaining.empty(); }
};

// A directed graph over the nodes 0..node_count()-1, stored as adjacency lists
// (one vector of successors and one of predecessors per node). It is not
// typed: callers map their own ids (SceneIdx, ...) to node numbers and back.
//
// Parallel edges and self-loops are allowed and counted as the edges they are;
// nothing is deduplicated. Every list keeps edges in the order they were added,
// and the traversals below follow that order, so results are deterministic
// (ADR 0004).
class Graph {
public:
    using Node = std::int32_t;

    // Called with each node as it is visited. May be empty (no callback). Must not
    // throw (the traversals are noexcept) and must not change the graph.
    using Visitor = std::function<void(Node)>;

    // A graph with `node_count` nodes and no edges. InvalidArgument when
    // node_count is negative.
    [[nodiscard]] static Result<Graph> create(Node node_count) noexcept;

    [[nodiscard]] std::size_t node_count() const noexcept { return successors_.size(); }
    [[nodiscard]] std::size_t edge_count() const noexcept { return edge_count_; }

    // Appends a node with no edges and returns its number (the old node_count()).
    Node add_node() noexcept;

    // Adds the edge from -> to. InvalidArgument, leaving the graph unchanged,
    // when either node is not in 0..node_count()-1.
    [[nodiscard]] Status add_edge(Node from, Node to) noexcept;

    // Nodes reached by an edge leaving `node` / nodes with an edge into `node`,
    // in the order the edges were added; a node appears once per parallel edge.
    // Precondition: `node` is a node of this graph; anything else terminates
    // (docs/specs/errors.md rule 6). The reference is valid until the next
    // add_node or add_edge.
    [[nodiscard]] const std::vector<Node>& successors(Node node) const noexcept;
    [[nodiscard]] const std::vector<Node>& predecessors(Node node) const noexcept;

    [[nodiscard]] bool has_node(Node node) const noexcept {
        return node >= 0 && static_cast<std::size_t>(node) < successors_.size();
    }

    // Breadth-first traversal from `start`: the start, then everything one edge
    // away, then two, ... Each reachable node is visited exactly once, in order
    // of distance from `start`; nodes at the same distance come in the order
    // their first discovering edge was added. `visit` is called as each node is
    // visited. Returns the visit order. InvalidArgument when `start` is not a node.
    [[nodiscard]] Result<std::vector<Node>> bfs(Node start,
                                                const Visitor& visit = {}) const noexcept;

    // Depth-first traversal from `start`, PRE-order: a node is visited when first
    // reached, and its successors are explored in edge order, each to the end
    // before the next. Each reachable node is visited exactly once. Iterative, so
    // a very long chain cannot overflow the stack. Returns the visit order.
    // InvalidArgument when `start` is not a node.
    [[nodiscard]] Result<std::vector<Node>> dfs(Node start,
                                                const Visitor& visit = {}) const noexcept;

    // The set of nodes reachable from `start` by zero or more edges, as a bitset
    // of node_count() bits. It always contains `start` itself, even without a
    // cycle. InvalidArgument when `start` is not a node.
    [[nodiscard]] Result<DynamicBitset> reachable_from(Node start) const noexcept;

    // Kahn's algorithm: a topological order, where every edge goes from an
    // earlier node to a later one. Among the nodes that can come next, the
    // SMALLEST node number always goes first, so the result is the same on every
    // run and does not depend on the order edges were added.
    //
    // When the graph has a cycle there is no order: the error is Infeasible, its
    // message says so, and its context names one concrete cycle and the nodes
    // that could not be placed (long lists are cut short; find_cycles gives them
    // in full). Self-loops count as cycles; parallel edges do not.
    [[nodiscard]] Result<std::vector<Node>> topological_sort() const noexcept;

    // The cycle information on its own, as data rather than text. For an acyclic
    // graph both lists are empty. The cycle is the first one a depth-first search
    // finds, starting from the smallest remaining node and following edges in the
    // order they were added; deterministic, but not the only cycle there may be.
    [[nodiscard]] CycleReport find_cycles() const noexcept;

private:
    explicit Graph(Node node_count);

    struct KahnResult {
        std::vector<Node> order;      // the nodes placed, in order
        std::vector<Node> remaining;  // the nodes not placed, ascending
    };
    [[nodiscard]] KahnResult kahn() const;
    // One cycle among the `remaining` nodes of a failed kahn().
    [[nodiscard]] std::vector<Node> cycle_among(const std::vector<Node>& remaining) const;

    std::vector<std::vector<Node>> successors_;
    std::vector<std::vector<Node>> predecessors_;
    std::size_t edge_count_ = 0;
};

}  // namespace cuecut::engine
