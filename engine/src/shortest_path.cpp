#include "cuecut/engine/shortest_path.hpp"

#include <algorithm>
#include <exception>
#include <functional>
#include <queue>
#include <string>
#include <utility>

namespace cuecut::engine {

namespace {

constexpr PathLength kMaxLength = std::numeric_limits<PathLength>::max();

Status invalid(std::string message, std::string detail) {
    return Status::error(StatusCode::InvalidArgument, std::move(message),
                         "shortest path: " + std::move(detail));
}

// a + b without wrapping. Both are >= 0. False when the sum would exceed int64.
bool checked_add(PathLength a, PathLength b, PathLength& out) noexcept {
    if (a > kMaxLength - b) {
        return false;
    }
    out = a + b;
    return true;
}

Status overflow() { return invalid("a path length does not fit in a 64-bit integer", "overflow"); }

}  // namespace

// ---- WeightedGraph -------------------------------------------------------------------------

WeightedGraph::WeightedGraph(Node node_count) : out_(static_cast<std::size_t>(node_count)) {}

Result<WeightedGraph> WeightedGraph::create(Node node_count) noexcept {
    if (node_count < 0) {
        return invalid("node count must not be negative",
                       "node_count=" + std::to_string(node_count));
    }
    return WeightedGraph{node_count};
}

Status WeightedGraph::add_edge(Node from, Node to, PathLength weight) noexcept {
    if (!has_node(from) || !has_node(to)) {
        return invalid("node is not part of this graph; valid nodes are 0.." +
                           std::to_string(static_cast<std::int64_t>(out_.size()) - 1),
                       "from=" + std::to_string(from) + ", to=" + std::to_string(to));
    }
    if (weight < 0) {
        return invalid("edge weight must not be negative",
                       "from=" + std::to_string(from) + ", to=" + std::to_string(to) +
                           ", weight=" + std::to_string(weight));
    }
    out_[static_cast<std::size_t>(from)].push_back(Edge{to, weight});
    ++edge_count_;
    return Status{};
}

const std::vector<WeightedGraph::Edge>& WeightedGraph::edges_from(Node node) const noexcept {
    if (!has_node(node)) {
        std::terminate();
    }
    return out_[static_cast<std::size_t>(node)];
}

// ---- ShortestPaths -------------------------------------------------------------------------

std::optional<PathLength> ShortestPaths::distance(Node node) const noexcept {
    if (node < 0 || static_cast<std::size_t>(node) >= distance_.size()) {
        std::terminate();
    }
    return distance_[static_cast<std::size_t>(node)];
}

std::optional<std::vector<ShortestPaths::Node>> ShortestPaths::path_to(Node node) const {
    if (!distance(node).has_value()) {
        return std::nullopt;
    }
    std::vector<Node> path;
    for (Node at = node; at != -1; at = parent_[static_cast<std::size_t>(at)]) {
        path.push_back(at);
    }
    std::reverse(path.begin(), path.end());
    return path;
}

std::vector<ShortestPaths::Node> ShortestPaths::unreachable() const {
    std::vector<Node> out;
    for (std::size_t i = 0; i < distance_.size(); ++i) {
        if (!distance_[i].has_value()) {
            out.push_back(static_cast<Node>(i));
        }
    }
    return out;
}

// ---- Dijkstra ------------------------------------------------------------------------------

Result<ShortestPaths> dijkstra(const WeightedGraph& graph, WeightedGraph::Node source) noexcept {
    if (!graph.has_node(source)) {
        return invalid("source is not a node of this graph; valid nodes are 0.." +
                           std::to_string(static_cast<std::int64_t>(graph.node_count()) - 1),
                       "source=" + std::to_string(source));
    }
    const std::size_t n = graph.node_count();
    ShortestPaths result;
    result.source_ = source;
    result.distance_.assign(n, std::nullopt);
    result.parent_.assign(n, -1);

    // Min-heap on (distance, node): equal distances settle the smaller node first, so the
    // order, and with strict-improvement relaxation the chosen paths, are deterministic.
    using Entry = std::pair<PathLength, WeightedGraph::Node>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> heap;
    std::vector<bool> settled(n, false);

    result.distance_[static_cast<std::size_t>(source)] = 0;
    heap.emplace(0, source);
    while (!heap.empty()) {
        const auto [dist, node] = heap.top();
        heap.pop();
        const auto u = static_cast<std::size_t>(node);
        if (settled[u]) {
            continue;  // a stale entry: a shorter one was settled earlier
        }
        settled[u] = true;
        for (const WeightedGraph::Edge& edge : graph.edges_from(node)) {
            PathLength candidate = 0;
            if (!checked_add(dist, edge.weight, candidate)) {
                return overflow();
            }
            const auto v = static_cast<std::size_t>(edge.to);
            if (settled[v]) {
                continue;
            }
            if (!result.distance_[v].has_value() || candidate < *result.distance_[v]) {
                result.distance_[v] = candidate;
                result.parent_[v] = node;
                heap.emplace(candidate, edge.to);
            }
        }
    }
    return result;
}

// ---- Floyd-Warshall ------------------------------------------------------------------------

std::optional<PathLength> DistanceMatrix::distance(Node from, Node to) const noexcept {
    if (from < 0 || to < 0 || static_cast<std::size_t>(from) >= count_ ||
        static_cast<std::size_t>(to) >= count_) {
        std::terminate();
    }
    return dist_[static_cast<std::size_t>(from) * count_ + static_cast<std::size_t>(to)];
}

std::vector<NodePair> DistanceMatrix::unreachable_pairs() const {
    std::vector<NodePair> out;
    for (std::size_t from = 0; from < count_; ++from) {
        for (std::size_t to = 0; to < count_; ++to) {
            if (from != to && !dist_[from * count_ + to].has_value()) {
                out.push_back(NodePair{static_cast<WeightedGraph::Node>(from),
                                       static_cast<WeightedGraph::Node>(to)});
            }
        }
    }
    return out;
}

Result<DistanceMatrix> floyd_warshall(const WeightedGraph& graph) noexcept {
    const std::size_t n = graph.node_count();
    DistanceMatrix result;
    result.count_ = n;
    result.dist_.assign(n * n, std::nullopt);
    auto at = [&](std::size_t i, std::size_t j) -> std::optional<PathLength>& {
        return result.dist_[i * n + j];
    };

    for (std::size_t i = 0; i < n; ++i) {
        at(i, i) = 0;
        for (const WeightedGraph::Edge& edge :
             graph.edges_from(static_cast<WeightedGraph::Node>(i))) {
            std::optional<PathLength>& cell = at(i, static_cast<std::size_t>(edge.to));
            if (!cell.has_value() || edge.weight < *cell) {
                cell = edge.weight;
            }
        }
    }
    for (std::size_t k = 0; k < n; ++k) {
        for (std::size_t i = 0; i < n; ++i) {
            const std::optional<PathLength> ik = at(i, k);
            if (!ik.has_value()) {
                continue;
            }
            for (std::size_t j = 0; j < n; ++j) {
                const std::optional<PathLength> kj = at(k, j);
                if (!kj.has_value()) {
                    continue;
                }
                PathLength through = 0;
                if (!checked_add(*ik, *kj, through)) {
                    return overflow();
                }
                std::optional<PathLength>& cell = at(i, j);
                if (!cell.has_value() || through < *cell) {
                    cell = through;
                }
            }
        }
    }
    return result;
}

// ---- Travel closure ------------------------------------------------------------------------

namespace {

enum class Metric : std::uint8_t { Duration, Cost };

// The stated legs of `matrix` as a weighted graph on one metric.
Result<WeightedGraph> metric_graph(const TravelMatrix& matrix, Metric metric) noexcept {
    Result<WeightedGraph> graph = WeightedGraph::create(matrix.location_count());
    if (!graph.ok()) {
        return graph;
    }
    for (std::int32_t from = 0; from < matrix.location_count(); ++from) {
        for (std::int32_t to = 0; to < matrix.location_count(); ++to) {
            if (from == to) {
                continue;
            }
            const Result<TravelLeg> leg = matrix.leg(LocationIdx{from}, LocationIdx{to});
            if (!leg.ok()) {
                continue;  // missing: no edge
            }
            const PathLength weight = metric == Metric::Duration
                                          ? static_cast<PathLength>(leg.value().duration_minutes)
                                          : static_cast<PathLength>(leg.value().cost.minor_units());
            if (Status s = graph.value().add_edge(from, to, weight); !s.ok()) {
                return s;
            }
        }
    }
    return graph;
}

}  // namespace

Result<TravelMatrix> travel_closure(const TravelMatrix& matrix) noexcept {
    const Result<WeightedGraph> duration_graph = metric_graph(matrix, Metric::Duration);
    if (!duration_graph.ok()) {
        return duration_graph.status();
    }
    const Result<WeightedGraph> cost_graph = metric_graph(matrix, Metric::Cost);
    if (!cost_graph.ok()) {
        return cost_graph.status();
    }
    const Result<DistanceMatrix> duration = floyd_warshall(duration_graph.value());
    if (!duration.ok()) {
        return duration.status();
    }
    const Result<DistanceMatrix> cost = floyd_warshall(cost_graph.value());
    if (!cost.ok()) {
        return cost.status();
    }

    Result<TravelMatrix> closed = TravelMatrix::create(matrix.location_count(), matrix.currency());
    if (!closed.ok()) {
        return closed;
    }
    for (std::int32_t from = 0; from < matrix.location_count(); ++from) {
        for (std::int32_t to = 0; to < matrix.location_count(); ++to) {
            if (from == to) {
                continue;
            }
            // Both metrics see the same edges, so a route exists for both or for neither.
            const std::optional<PathLength> d = duration.value().distance(from, to);
            const std::optional<PathLength> c = cost.value().distance(from, to);
            if (!d.has_value() || !c.has_value()) {
                continue;  // no route: stays missing
            }
            if (*d > std::numeric_limits<std::int32_t>::max()) {
                return invalid("a closed travel duration does not fit in 32 bits",
                               "from=" + std::to_string(from) + ", to=" + std::to_string(to));
            }
            const Status set = closed.value().set(
                LocationIdx{from}, LocationIdx{to},
                TravelLeg{static_cast<std::int32_t>(*d), Money{*c, matrix.currency()}});
            if (!set.ok()) {
                return set;
            }
        }
    }
    return closed;
}

bool satisfies_triangle_inequality(const TravelMatrix& matrix) noexcept {
    const Result<TravelMatrix> closed = travel_closure(matrix);
    if (!closed.ok()) {
        return false;
    }
    const std::int32_t n = matrix.location_count();
    for (std::int32_t from = 0; from < n; ++from) {
        for (std::int32_t to = 0; to < n; ++to) {
            const LocationIdx a{from};
            const LocationIdx b{to};
            if (matrix.has_leg(a, b) != closed.value().has_leg(a, b)) {
                return false;  // a route exists but the pair is not stated
            }
            if (matrix.has_leg(a, b) &&
                !(matrix.leg(a, b).value() == closed.value().leg(a, b).value())) {
                return false;  // a shorter route exists
            }
        }
    }
    return true;
}

}  // namespace cuecut::engine
