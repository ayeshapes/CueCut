# 0007. Hard constraints are evaluated through a registry of evaluators

- **Status:** Proposed
- **Date:** 2026-11-28
- **Tickets:** M4-14

## Context

`ConstraintSpec` only describes a constraint. The solver and the validator must both ask the
same three questions of every hard constraint: does this schedule respect it, may this scene be
added without breaking it, and why is it broken. Hard constraints are never relaxed silently,
every conflict is reported by tag, and no exception crosses the engine boundary.

## Decision

- Each hard spec gets a `HardConstraint` evaluator with `is_satisfied`, `can_place` and
  `explain`, and the spec's unique tag. A `HardConstraintRegistry` holds them in order.
- The three calls take the `ProblemInstance` and the `Schedule` as arguments; an evaluator
  holds only its tag and type, so it is stateless and cannot outlive its problem by mistake.
- `can_place(S, p)` equals `is_satisfied(S + p)` whenever `is_satisfied(S)` holds. A test
  checks this exhaustively on a small problem for every evaluator.
- The public calls are non-virtual and refuse first: a schedule that is not the problem's is
  never satisfied and a placement that `Schedule::add_scene` would refuse is never allowed;
  only then does the constraint's own virtual run. A new constraint cannot skip these checks.
- A schedule is judged by what it holds; an unplaced scene breaks no rule.
- Building a registry from a `ConstraintSet` fails with `InvalidArgument` when a hard spec has
  no evaluator yet. It is never skipped.
- Only the types that need nothing beyond `ProblemInstance` and `Schedule` have evaluators now:
  actor and location availability, contract window, dependencies.

## Alternatives considered

- **Evaluators hold a reference to the problem.** Shorter calls, but a dangling reference
  once the problem is destroyed or moved.
- **`can_place` as a copy, add and `is_satisfied`.** Always agrees, but costs a schedule copy
  for every move a solver tries.
- **Skip hard constraints that have no evaluator.** Lets the registry build today, but relaxes
  a hard constraint silently, which the project forbids.
- **Require every predecessor to be placed first.** Simpler `Dependencies`, but forces
  insertion in topological order.

## Consequences

### Benefits

- One interface for the solver, the validator and the explanation shown to users.
- `can_place` is cheap and tested against the slow, obviously correct definition.
- An unsupported hard constraint is an error at build time, not a missed violation.

### Trade-offs we accept

- Several hard types cannot be registered until their evaluators exist, so a problem that
  uses them cannot yet build a registry.
- `can_place` is only meaningful on a schedule that already satisfies the constraint.
- Each new evaluator must write both a schedule check and a placement check; the agreement test
  has to be extended with it.
