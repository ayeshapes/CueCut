#include "cuecut/engine/graph.hpp"

#include <algorithm>
#include <exception>
#include <functional>
#include <queue>
#include <string>
#include <utility>

namespace cuecut::engine {

namespace {

Status invalid_graph(std::string message, const std::string& detail) {
    return Status::error(StatusCode::InvalidArgument, std::move(message), "graph: " + detail);
}

Status bad_node(const Graph& graph, const char* role, Graph::Node node) {
    return invalid_graph("node is not part of this graph; valid nodes are 0.." +
                             std::to_string(static_cast<std::int64_t>(graph.node_count()) - 1),
                         std::string(role) + "=" + std::to_string(node));
}

// "3 -> 5 -> 7 -> 3" for the cycle {3, 5, 7}.
std::string describe_cycle(const std::vector<Graph::Node>& cycle) {
    std::string text;
    for (const Graph::Node node : cycle) {
        text += std::to_string(node) + " -> ";
    }
    text += std::to_string(cycle.front());
    return text;
}

// "1, 4, 9 (+12 more)": at most kMaxListed nodes, then a count of the rest.
std::string describe_nodes(const std::vector<Graph::Node>& nodes) {
    constexpr std::size_t kMaxListed = 20;
    std::string text;
    for (std::size_t i = 0; i < nodes.size() && i < kMaxListed; ++i) {
        if (i != 0) {
            text += ", ";
        }
        text += std::to_string(nodes[i]);
    }
    if (nodes.size() > kMaxListed) {
        text += " (+" + std::to_string(nodes.size() - kMaxListed) + " more)";
    }
    return text;
}

// One node on a depth-first search path and how many of its successors are handled.
struct SearchFrame {
    Graph::Node node;
    std::size_t next_child;
};

// The nodes of `path` from the first occurrence of `from` to the end: the cycle
// closed by an edge from the last node back to `from`.
std::vector<Graph::Node> path_from(const std::vector<SearchFrame>& path, Graph::Node from) {
    const auto first = std::find_if(
        path.begin(), path.end(), [from](const SearchFrame& frame) { return frame.node == from; });
    std::vector<Graph::Node> cycle;
    for (auto it = first; it != path.end(); ++it) {
        cycle.push_back(it->node);
    }
    return cycle;
}

}  // namespace

Graph::Graph(Node node_count)
    : successors_(static_cast<std::size_t>(node_count)),
      predecessors_(static_cast<std::size_t>(node_count)) {}

Result<Graph> Graph::create(Node node_count) noexcept {
    if (node_count < 0) {
        return invalid_graph("node count must not be negative",
                             "node_count=" + std::to_string(node_count));
    }
    return Graph{node_count};
}

Graph::Node Graph::add_node() noexcept {
    successors_.emplace_back();
    predecessors_.emplace_back();
    return static_cast<Node>(successors_.size() - 1);
}

Status Graph::add_edge(Node from, Node to) noexcept {
    if (!has_node(from)) {
        return bad_node(*this, "from", from);
    }
    if (!has_node(to)) {
        return bad_node(*this, "to", to);
    }
    successors_[static_cast<std::size_t>(from)].push_back(to);
    predecessors_[static_cast<std::size_t>(to)].push_back(from);
    ++edge_count_;
    return Status{};
}

const std::vector<Graph::Node>& Graph::successors(Node node) const noexcept {
    if (!has_node(node)) {
        std::terminate();
    }
    return successors_[static_cast<std::size_t>(node)];
}

const std::vector<Graph::Node>& Graph::predecessors(Node node) const noexcept {
    if (!has_node(node)) {
        std::terminate();
    }
    return predecessors_[static_cast<std::size_t>(node)];
}

Result<std::vector<Graph::Node>> Graph::bfs(Node start, const Visitor& visit) const noexcept {
    if (!has_node(start)) {
        return bad_node(*this, "start", start);
    }
    DynamicBitset seen(node_count());
    std::vector<Node> order;  // doubles as the queue: `head` marks the next node to expand
    seen.set(static_cast<std::size_t>(start));
    order.push_back(start);
    if (visit) {
        visit(start);
    }
    for (std::size_t head = 0; head < order.size(); ++head) {
        for (const Node next : successors_[static_cast<std::size_t>(order[head])]) {
            const auto index = static_cast<std::size_t>(next);
            if (!seen.test(index)) {
                seen.set(index);
                order.push_back(next);
                if (visit) {
                    visit(next);
                }
            }
        }
    }
    return order;
}

Result<std::vector<Graph::Node>> Graph::dfs(Node start, const Visitor& visit) const noexcept {
    if (!has_node(start)) {
        return bad_node(*this, "start", start);
    }
    // One frame per node on the current path: the node and how many of its
    // successors have been handled. This reproduces recursive pre-order without recursion.
    struct Frame {
        Node node;
        std::size_t next_child;
    };
    DynamicBitset seen(node_count());
    std::vector<Node> order;
    std::vector<Frame> stack;

    const auto enter = [&](Node node) {
        seen.set(static_cast<std::size_t>(node));
        order.push_back(node);
        if (visit) {
            visit(node);
        }
        stack.push_back(Frame{node, 0});
    };

    enter(start);
    while (!stack.empty()) {
        Frame& top = stack.back();
        const std::vector<Node>& children = successors_[static_cast<std::size_t>(top.node)];
        if (top.next_child == children.size()) {
            stack.pop_back();
            continue;
        }
        const Node child = children[top.next_child];
        ++top.next_child;  // before enter(): it may reallocate the stack and invalidate `top`
        if (!seen.test(static_cast<std::size_t>(child))) {
            enter(child);
        }
    }
    return order;
}

Result<DynamicBitset> Graph::reachable_from(Node start) const noexcept {
    if (!has_node(start)) {
        return bad_node(*this, "start", start);
    }
    DynamicBitset seen(node_count());
    std::vector<Node> pending{start};
    seen.set(static_cast<std::size_t>(start));
    while (!pending.empty()) {
        const Node node = pending.back();
        pending.pop_back();
        for (const Node next : successors_[static_cast<std::size_t>(node)]) {
            const auto index = static_cast<std::size_t>(next);
            if (!seen.test(index)) {
                seen.set(index);
                pending.push_back(next);
            }
        }
    }
    return seen;
}

Graph::KahnResult Graph::kahn() const {
    const std::size_t count = node_count();
    std::vector<std::size_t> in_degree(count);
    // A min-heap, so the smallest available node always goes next.
    std::priority_queue<Node, std::vector<Node>, std::greater<>> available;
    for (std::size_t i = 0; i < count; ++i) {
        in_degree[i] = predecessors_[i].size();  // once per parallel edge, like the decrements
        if (in_degree[i] == 0) {
            available.push(static_cast<Node>(i));
        }
    }
    KahnResult result;
    result.order.reserve(count);
    while (!available.empty()) {
        const Node node = available.top();
        available.pop();
        result.order.push_back(node);
        for (const Node next : successors_[static_cast<std::size_t>(node)]) {
            if (--in_degree[static_cast<std::size_t>(next)] == 0) {
                available.push(next);
            }
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (in_degree[i] != 0) {
            result.remaining.push_back(static_cast<Node>(i));
        }
    }
    return result;
}

std::vector<Graph::Node> Graph::cycle_among(const std::vector<Node>& remaining) const {
    // Depth-first search over the remaining nodes only. A node is white (0, not
    // seen), grey (1, on the current path) or black (2, fully explored). An edge to
    // a grey node closes a cycle: the path from that node to here.
    constexpr std::uint8_t kWhite = 0;
    constexpr std::uint8_t kGrey = 1;
    constexpr std::uint8_t kBlack = 2;
    using Frame = SearchFrame;
    DynamicBitset in_remaining(node_count());
    for (const Node node : remaining) {
        in_remaining.set(static_cast<std::size_t>(node));
    }
    std::vector<std::uint8_t> color(node_count(), kWhite);
    std::vector<Frame> path;

    for (const Node start : remaining) {
        if (color[static_cast<std::size_t>(start)] != kWhite) {
            continue;
        }
        color[static_cast<std::size_t>(start)] = kGrey;
        path.push_back(Frame{start, 0});
        while (!path.empty()) {
            Frame& top = path.back();
            const std::vector<Node>& children = successors_[static_cast<std::size_t>(top.node)];
            if (top.next_child == children.size()) {
                color[static_cast<std::size_t>(top.node)] = kBlack;
                path.pop_back();
                continue;
            }
            const Node child = children[top.next_child];
            ++top.next_child;
            if (!in_remaining.test(static_cast<std::size_t>(child))) {
                continue;
            }
            const std::uint8_t child_color = color[static_cast<std::size_t>(child)];
            if (child_color == kGrey) {
                return path_from(path, child);
            }
            if (child_color == kWhite) {
                color[static_cast<std::size_t>(child)] = kGrey;
                path.push_back(Frame{child, 0});
            }
        }
    }
    return {};  // not reached when `remaining` came from a failed kahn()
}

CycleReport Graph::find_cycles() const noexcept {
    KahnResult kahn_result = kahn();
    CycleReport report;
    if (!kahn_result.remaining.empty()) {
        report.cycle = cycle_among(kahn_result.remaining);
        report.remaining = std::move(kahn_result.remaining);
    }
    return report;
}

Result<std::vector<Graph::Node>> Graph::topological_sort() const noexcept {
    KahnResult kahn_result = kahn();
    if (kahn_result.remaining.empty()) {
        return std::move(kahn_result.order);
    }
    const std::vector<Node> cycle = cycle_among(kahn_result.remaining);
    if (cycle.empty()) {
        return Status::error(StatusCode::Internal, "graph left nodes unplaced but has no cycle",
                             "graph: nodes " + describe_nodes(kahn_result.remaining));
    }
    return Status::error(
        StatusCode::Infeasible, "graph has a cycle, so no topological order exists",
        "graph: cycle " + describe_cycle(cycle) +
            "; nodes in or behind a cycle: " + describe_nodes(kahn_result.remaining));
}

}  // namespace cuecut::engine
