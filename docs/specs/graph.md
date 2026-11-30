# Graph (`graph.hpp`)

A directed graph over the dense node numbers `0..node_count()-1`, stored as
adjacency lists (successors and predecessors, one vector each per node). It is
deliberately **not typed**: callers map their own indices (`SceneIdx`, ...) to
node numbers. Used for scene dependencies and reachability.

| Call | Meaning |
|------|---------|
| `Graph::create(n)` | `n` nodes, no edges; `InvalidArgument` when `n < 0` |
| `add_node()` | appends a node, returns its number |
| `add_edge(from, to)` | `InvalidArgument` (graph unchanged) when a node does not exist |
| `successors(n)`, `predecessors(n)` | adjacency lists, in the order edges were added |
| `node_count()`, `edge_count()` | counts (parallel edges count separately) |
| `bfs(start, visitor)`, `dfs(start, visitor)` | traversals; return the visit order |
| `reachable_from(start)` | `DynamicBitset` of every node reachable from `start` |
| `topological_sort()` | Kahn's algorithm: an order with every edge forward, or an `Infeasible` error naming a cycle |
| `find_cycles()` | the same cycle information as data: `CycleReport{remaining, cycle}` |

## Choices to know about

1. **Parallel edges and self-loops are allowed** and counted as edges; nothing is
   deduplicated. A node still appears in a traversal once. Cycle and self-dependency
   checks belong to problem-level validation, not to the graph.
2. **Traversal order is deterministic**: successors are followed in the order the
   edges were added, never by node number or hash order (ADR 0004).
3. **BFS** visits by distance from `start`. **DFS** is **pre-order** (a node is
   visited when first reached) and **iterative**, so a 100000-node chain cannot
   overflow the stack.
4. **`reachable_from` includes `start` itself**, whether or not it is on a cycle
   (reachable by zero or more edges).
5. **Bad input is an error, bad calls terminate.** A start node or edge endpoint that
   is not a node returns `InvalidArgument`, because it can come from data.
   `successors` / `predecessors` on a node that does not exist is a programming
   error and terminates (errors.md rule 6).
6. **The visitor** is optional, is called as each node is visited, and must not throw
   or change the graph (the traversals are `noexcept`).

## Topological sort and cycles (M1-12)

`topological_sort()` runs Kahn's algorithm with a min-heap, so **among the nodes that
can come next, the smallest node number always goes first**. The result is the same on
every run and does not depend on the order edges were added (ties never fall back to
insertion order). Cost: O(E + V log V).

When there is a cycle there is no order. The error is `Infeasible`
(`graph has a cycle, so no topological order exists`); its context names one concrete
cycle and the nodes that could not be placed, e.g.
`graph: cycle 0 -> 1 -> 2 -> 0; nodes in or behind a cycle: 0, 1, 2, 4`. The list is cut
after 20 nodes (`(+12 more)`). `Status` carries only text, so `find_cycles()` returns
the same facts as data:

- `remaining`: the nodes Kahn's algorithm could not place, ascending. This is "the
  nodes that remain", and it **includes nodes only behind a cycle** (reachable from one
  but not on one); it is not the exact set of nodes lying on cycles, which would need
  strongly connected components. Empty exactly when the graph is acyclic.
- `cycle`: one closed path `v0, v1, ..., vk-1` (edge `vi -> vi+1`, and `vk-1 -> v0`; a
  self-loop is `{v}`), all inside `remaining`. It is the first cycle a depth-first
  search finds, starting from the smallest remaining node and following edges in
  insertion order: deterministic, but not the only cycle that may exist.

A self-loop is a cycle; parallel edges are not. Callers map `Infeasible` to their own
meaning (for scenes: circular dependencies).

Tests: `tests/engine/graph_test.cpp` and `graph_topological_test.cpp`: line, tree, diamond DAG, cycle, disconnected
components, self-loop, parallel edges, a 100000-node chain, and a 100000-edge random
graph (fixed seed) where bfs, dfs and `reachable_from` are checked against an
independent reference. The tests assert no timings (testing.md); the large cases
only show the traversals finish and stay correct.
