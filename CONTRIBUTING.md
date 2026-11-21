# Contributing to CueCut

One ticket, one branch, one pull request. Read `README.md` for the architecture
and the non-negotiable rules (integer money and time, hard constraints never
relaxed silently, determinism, no exceptions across the engine boundary).

## Branches

Format: `<TICKET-ID>-<short-kebab-description>`, ticket ID first.

- `M0-07-contributing-rules`
- `M2-04-hold-conflict-detection`

Branch from an up-to-date `main`. One ticket per branch; do not mix tickets.

## Commits

Format: `<TICKET-ID>: <imperative summary>`

```
M2-04: detect actor hold conflicts across company moves

Explain why, not what, in the body. Wrap at 72 columns.
List assumptions and any TODO(<ticket-id>) stubs you created.
```

- Summary: 72 characters or fewer, imperative mood ("add", not "added").
- Commit small, coherent steps. The tests for a change go in the same commit as
  the change, or in an earlier one.

## Pull requests

- **Size:** aim for under 400 changed lines (excluding generated files and
  fixtures). Above about 800, split it. A reviewer should finish in 30 minutes.
- **Title:** `<TICKET-ID>: <summary>`, same as the main commit.
- **Description:** fill in the template, including assumptions and risks.
- **Draft first** if you want early feedback on direction.
- Keep a PR to one concern: no drive-by refactors or formatting of unrelated code.
- If a dependency from another ticket is missing, add the smallest interface,
  mark it `TODO(<ticket-id>)`, and say so in the PR.

## Reviews

- Every PR needs at least one approval from a CODEOWNER of the files it touches.
- Reviewers respond within one working day. Authors reply to every comment
  and resolve it by changing the code or explaining why not.
- Reviewers check: the ticket's acceptance criteria, the non-negotiable rules,
  test quality (does the test fail without the change?), naming in domain terms,
  and that no hard constraint is relaxed silently.
- Distinguish blocking comments from suggestions (prefix suggestions with `nit:`).
- Do not merge with failing checks. Squash-merge keeps the `<TICKET-ID>: ...` summary.

## Definition of done

A ticket is done when all of these hold:

1. **Reviewed:** approved by a CODEOWNER.
2. **Tests passing:** new behaviour has GoogleTest coverage, named per `docs/specs/testing.md`.
3. **Docs or ADR updated:** behaviour changes update `docs/specs`; design decisions get an ADR in `docs/adr`.
4. **CI green:** build (debug, release), clang-format and clang-tidy pass.
5. **No new warnings:** the build uses `-Werror`; do not suppress warnings to pass.
6. **Sanitizers clean:** the `debug-asan` build and tests pass.

## Checking locally

Set `VCPKG_ROOT` (see README), then:

```
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset debug-asan && cmake --build --preset debug-asan && ctest --preset debug-asan
git ls-files '*.cpp' '*.hpp' '*.h' | xargs clang-format-18 -i    # format
```

clang-tidy needs `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON` on the configure step; CI
shows how it is invoked.
