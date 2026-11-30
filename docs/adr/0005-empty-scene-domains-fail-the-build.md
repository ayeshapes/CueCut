# 0005. An empty scene domain fails the problem build

- **Status:** Proposed
- **Date:** 2026-11-28
- **Tickets:** M1-16

## Context

`ProblemInstance` computes the days each scene may be shot on. A scene with no
such day makes the problem unsolvable, and hard constraints are never relaxed
silently. The builder must report such scenes by name.

## Decision

`ProblemInstance::create` returns `Infeasible` when any domain is empty. The
context lists every affected scene by external id, in scene order. No instance
is returned, so every instance that exists has a non-empty domain per scene.

## Alternatives considered

- **Build the instance and expose a list of empty scenes.** Gives callers
  structured data and the other domains, but a caller can forget to look.
- **Stop at the first empty scene.** The user would fix one scene per run.

## Consequences

### Benefits

- The solver never has to handle an empty domain, and none can be ignored.

### Trade-offs we accept

- `Status` carries only text, and callers must not branch on it (errors.md rule
  3). An API or UI that needs the affected scenes as data will need a structured
  report beside this error; revisit then.
- The other scenes' domains cannot be inspected for a rejected problem.
