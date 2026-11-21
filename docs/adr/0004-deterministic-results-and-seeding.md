# 0004. Results are deterministic for a given seed

- **Status:** Accepted
- **Date:** 2026-11-22
- **Tickets:** M0-01

## Context

For a fixed input, profile and seed the engine must return the same schedule.
Bug reports, regression tests and audit all depend on it. The optimizer needs
randomness (restarts, tie-breaking), but `std::random_device`, hash-map
iteration order and the standard distributions
(`std::uniform_int_distribution`, `std::shuffle`) differ across standard
libraries and platforms.

## Decision

- The caller supplies a mandatory 64-bit `seed` in the solve request; the
  engine never seeds from time or hardware. The seed is echoed in the output.
- **Generator:** xoshiro256**, implemented in the engine (about 40 lines).
- **Seed expansion:** with `G = 0x9E3779B97F4A7C15`, and `mix64` the
  SplitMix64 finalizer (`z = (z ^ z>>30) * 0xBF58476D1CE4E5B9;
  z = (z ^ z>>27) * 0x94D049BB133111EB; return z ^ z>>31`):
  1. `key_r = mix64(seed + (r + 1) * G)` for run `r` (all wrapping uint64);
  2. the four xoshiro state words are the first four SplitMix64 outputs
     started from state `key_r`.
  Each run `r` (restart, worker, repetition) gets its own stream; runs never share a generator.
- **Bounded integers:** rejection sampling on the raw 64-bit output. Shuffles
  are our own Fisher-Yates using it. Standard distributions and `std::shuffle` are banned.
- Results never depend on hash-map iteration order, pointer values, thread
  timing or floating point. Collections that feed a result are iterated in id order.
- Output records an `rng_version`. Changing the generator or expansion needs a new ADR.

## Alternatives considered

- **`std::mt19937` with standard distributions.** Rejected: the generator is
  portable, the distributions are not, so results differ per standard library.
- **PCG64.** Rejected: its reference implementation wants 128-bit integers, which are not portable.
- **Random seed recorded after the run.** Rejected: tests and callers cannot ask for a reproducible run.
- **Caller supplies one seed per component.** Rejected: burdens every caller and invites mistakes.

## Consequences

### Benefits

- A report of input, profile and seed reproduces the result on any platform.
- Golden-output regression tests are possible.

### Trade-offs we accept

- We own and test the generator, bounded sampling and shuffle (with published test vectors).
- Hash maps are allowed for lookup only; any result-affecting iteration must be sorted first.
- Parallel work must combine results in a fixed order, which limits parallel designs.
- Changing the generator changes every result and invalidates golden files.
- xoshiro256** is not cryptographic; that is acceptable here.
