# Shortest paths (`shortest_path.hpp`)

Dijkstra, Floyd-Warshall and the travel closure. Lengths are `int64` (`PathLength`):
minutes or minor units of money, never floating point.

## WeightedGraph

Nodes `0..node_count()-1`, directed edges with a **non-negative** integer weight, in
adjacency lists. Parallel edges and self-loops are allowed; the algorithms use the lightest
parallel edge and ignore self-loops. `add_edge` returns `InvalidArgument`, changing nothing,
for a node outside the graph or a negative weight, so a negative weight can never reach an
algorithm. (The unweighted `Graph` of M1-11 is separate: it has no weights.)

## dijkstra(graph, source) -> ShortestPaths

Single source, binary heap, `O((V + E) log V)`.

| Call | Meaning |
|------|---------|
| `distance(n)` | shortest length source -> n; `0` for the source; **`nullopt` when unreachable** (never a sentinel or 0) |
| `reachable(n)` | has a distance |
| `path_to(n)` | `source, ..., n` (both ends included); `nullopt` when unreachable |
| `unreachable()` | nodes with no path, ascending |

`InvalidArgument` when `source` is not a node. An out-of-range node passed to `distance` is a
programming error and terminates (errors.md rule 6).

## floyd_warshall(graph) -> DistanceMatrix

All pairs, `O(V^3)`, dense `V*V` storage. `distance(from, to)` is `nullopt` when there is no
path and `0` on the diagonal. `unreachable_pairs()` lists every ordered pair `from != to` with
no path, sorted by `from` then `to`.

## travel_closure(TravelMatrix) -> Result<TravelMatrix>

Returns a new matrix in which every leg is the best way of getting there through any
sequence of stated legs, so for every `a, b, c` with all three legs present:

    duration(a,c) <= duration(a,b) + duration(b,c)
    cost(a,c)     <= cost(a,b)     + cost(b,c)

`satisfies_triangle_inequality(matrix)` is true exactly when a matrix equals its own closure.

### Choices to know about

1. **Duration and cost are closed independently.** The closed duration is the shortest total
   duration over all routes and the closed cost is the cheapest total cost over all routes;
   they may come from different routes. Example: direct 0 -> 2 takes 100 min and costs 5;
   via 1 it takes 30 min and costs 100. The closure gives `{30 min, 5}`, which no single trip
   has. This gives the scheduler a valid lower bound on each quantity, not a quote for one
   trip. A closure that kept one route's duration and cost together would need a rule for
   which metric wins, and the proposal does not give one.
2. **Unreachable pairs stay missing, not zero.** A pair with no route in the stated legs is
   missing in the result; `missing_pairs()` lists them exactly as for any `TravelMatrix`
   (errors.md rule 4). Both metrics see the same legs, so a route exists for both or neither.
3. **Closure also fills gaps that have a route.** If 0 -> 1 and 1 -> 2 are stated but 0 -> 2
   is not, the closure states 0 -> 2. Such a matrix therefore fails
   `satisfies_triangle_inequality`.
4. **Stated legs are only improved**, never made worse, and zero legs stay zero. Direction is
   respected: the way back is closed separately from the way out.
5. **Self travel** is zero and is never routed through (the diagonal stays `{0, 0}`).
6. **Overflow is an error, never a wrap.** A path length beyond `int64`, or a closed duration
   beyond `int32`, returns `InvalidArgument`.
7. **The input is not modified.**

## Determinism (ADR 0004)

Dijkstra settles nodes in `(distance, node)` order and replaces a node's parent only on a
strictly shorter distance. For a given graph and edge order the reported paths are therefore
fixed; among equal-length paths the one through the smaller-numbered settled node is kept
(see the tie test: via 1 beats via 2 in either edge order). Distances never depend on order.
