## Ticket

<!-- e.g. M2-04. One ticket per PR. Title format: "M2-04: <summary>" -->

## Summary

<!-- What changed and why, in a few sentences. -->

## Files created or changed

<!-- Group by directory if long. -->

## Assumptions and risks

<!-- Assumptions you made where the ticket was silent.
     Risks: behaviour that could surprise, performance, determinism, migration.
     TODO(<ticket-id>) stubs you created for missing dependencies. Write "None" if none. -->

## Definition of done

- [ ] Reviewed by a CODEOWNER
- [ ] Tests passing (new behaviour covered; naming per `docs/specs/testing.md`)
- [ ] Docs or ADR updated (or not needed, and why: ______)
- [ ] CI green
- [ ] No new warnings (nothing suppressed to get a pass)
- [ ] Sanitizers clean (`debug-asan` build and tests)

## Non-negotiable rules

- [ ] Money is integer minor units; time is integer minutes plus day indices; no floating point in cost or time code
- [ ] No hard constraint relaxed silently; every returned schedule passes the validator
- [ ] Results deterministic for a fixed input, profile and seed
- [ ] No exceptions cross the engine boundary
