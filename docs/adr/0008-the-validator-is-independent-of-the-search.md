# 0008. The validator is independent of the search

- **Status:** Proposed
- **Date:** 2026-11-28
- **Tickets:** M4-22, M4-23

## Context

Every schedule the engine returns must pass the validator (README). If the validator and the search
used the same code to decide what a violation is, a bug in that code would make the search produce
schedules the validator also accepts. ADR 0007 made the hard-constraint evaluators the interface the
search uses (`can_place`), so using them in the validator would be exactly that sharing.

## Decision

- The validator is its own target, `cuecut_validator`, in `engine/validator/`. It re-implements each
  rule from the constraint spec and does not use `hard_constraint.hpp`.
- It may use the engine's data model only. The link list is limited to `cuecut_engine` (configure
  fails otherwise) and a CI grep, `tools/check_validator_boundary.sh`, fails on any include that is
  not on a closed allow list or that matches the deny-list in `tools/validator_deny_list.txt`, the
  one file to extend when the search gets a new directory.
- The two implementations are compared in a test (`ValidatorAgreement`) over every complete
  schedule of a small problem. Only that test includes both.
- A hard constraint the validator cannot check is an error, as in ADR 0007.
- The violation injection suite (M4-23) is data: one JSON file per case under
  `tests/fixtures/violations/cases/`, each with its hand calculation, read when the test runs. It
  runs the validator only and does not include `hard_constraint.hpp`; a hard constraint of the shared
  set without a case file fails a test.

## Alternatives considered

- **Validator calls the evaluators.** Less code, but one bug hides in both. Rejected.
- **Deny list only (grep for "search").** A search header named `move_generator.hpp` would pass. The
  allow list is closed, so a new header must be argued for.
- **A separate `cuecut_model` target now.** The strongest link-level boundary, but it moves every
  engine source and header. Deferred until the search exists; see the known gap in
  `docs/specs/validator.md`.

## Consequences

### Benefits

- A schedule is accepted by two implementations that share only data types.
- A search header in the validator breaks CI, not a review comment.

### Trade-offs we accept

- Each rule is written twice and must be kept in step; the agreement test catches drift.
- Until the model is split out, the link list alone does not stop a header reaching the search.
- The allow list needs a one-line edit when the validator genuinely needs another model header.
