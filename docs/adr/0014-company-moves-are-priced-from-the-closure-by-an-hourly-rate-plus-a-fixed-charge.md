# 0014. Company moves are priced from the travel closure's minutes at an hourly rate, plus a fixed charge; an unroutable move is an error

- **Status:** Proposed
- **Date:** 2026-11-30
- **Tickets:** M4-08

## Context

A company move is two consecutive scenes on the same day at different locations. M4-08 prices it
as the travel time from the travel closure (M1-13), converted to a move charge by a configurable
rate, plus a fixed charge per move, and says a pair with no known travel time is an error, not
zero. The ticket leaves open the unit of the rate, what happens to the leg's own `cost`, what
"error" means as a status code, how the closure reaches the pricer, and what the pricer reads a
schedule from. `ProblemInstance` holds no travel matrix, and no schedule-wide cost evaluator
exists yet.

## Decision

- **The rate is per hour,** in minor units: `travel charge = rate_per_hour * minutes / 60`,
  rounded half up **once per move** with `multiply` then `divide(..., 60, HalfUp)`. This is how the
  hourly actor rule rounds (ADR 0011). The fixed charge is added to the rounded travel charge.
- **Only the closure's minutes are used.** A `TravelLeg` also carries a `cost`; it is not a move
  charge and is ignored, as is the matrix's currency. The plan is in the currency of the rates.
- **A move is a pair of neighbouring slots of one day** with different `LocationIdx`. Two scenes at
  one location are not a move. The last scene of a day and the first of the next are not a pair.
  A leg of 0 minutes between different locations is still a move and pays the fixed charge.
- **`CompanyMoveCosting::create` closes the stated matrix once** (`travel_closure`) and keeps the
  closure. `price` therefore never sees an unclosed matrix, and the closure is not recomputed per
  schedule. Passing an already closed matrix is harmless: the closure of a closure is itself.
- **No route is `NotFound`,** the code `TravelMatrix::leg` already uses for a missing pair. The
  whole schedule is scanned, no plan is returned, the message gives the number of moves that
  cannot be priced and the context names the first one (day, both locations, both scenes). A
  missing pair after closure means no route in that direction, never "not stated".
- **One `COMPANY_MOVE` line per move,** over `[d, d + 1)`, with the move's whole amount, charged to
  the location moved **to** (cost-model.md, decision 4). The structured split (minutes, travel
  charge, fixed charge) is in `CompanyMovePlan::moves`; the line's note says the minutes. A free
  move keeps its line at 0.
- **Bad input is `InvalidArgument`:** a negative rate or fixed charge, rates in two currencies, a
  schedule whose scene count differs from the instance's, a matrix that does not cover exactly the
  instance's locations, and any charge, amount or total that does not fit in int64. `rate * minutes`
  must fit even when the quotient would.
- **The input is the `Schedule`, the `ProblemInstance` and the stated matrix.** Nothing new is
  added to the instance or to its JSON; where the matrix and the rates come from in a full
  evaluator is a later ticket (`TODO(M4-NEW)` in the spec).

## Alternatives considered

- **A rate per minute.** Simpler, but a normal hourly figure such as 1,000 per hour is 16.67 per
  minute and cannot be written; the rate would have to be rounded before use.
- **Charge the leg's own `cost` too** (or instead). The ticket says "travel time converted ...
  by a configurable rate"; a second, independent travel price would double-charge or need its own
  rule for which wins. Left out; adding it is a one-line change in `price_move`.
- **Take the closure as an argument.** Cheaper to call, but a caller could pass the stated matrix,
  and a longer direct leg or a missing indirect pair would then be priced or reported wrongly with
  no sign. Closing inside `create` makes the mistake unrepresentable.
- **`Infeasible` for no route.** That code means no schedule satisfies the hard constraints. A
  schedule with an unroutable neighbour is not necessarily unschedulable (another order may be
  routable), and this function is pricing, not deciding; `NotFound` matches `TravelMatrix::leg`.
- **Stop at the first unroutable move.** Less code, but a person fixing a travel matrix would
  find the gaps one run at a time.
- **Two lines per move (travel, fixed),** as M4-06 does for pickup. Not needed: both would share
  the component, resource and day, so only the note could tell them apart, and the plan already
  has the split as fields.
- **A new `CostComponent`.** `CompanyMove` (value 4) already exists; none is needed.
- **Read the matrix from `ProblemInstance`.** The instance has no matrix; adding one changes the
  instance JSON and the importer, which M4-08 does not ask for.

## Consequences

### Benefits

- Every number in the tests is a product and a sum of two small amounts, worked by hand.
- The closure is built once and a move can never be priced from a longer direct leg.
- A gap in the travel data cannot become a free move; it stops the pricing with a named move.

### Trade-offs we accept

- **Two readings are unconfirmed with practitioners:** that the rate is per hour of travel, and
  that the leg's `cost` is not charged on top. Both change the numbers for the same schedule.
- **Rounding is per move,** so the total of many short moves can differ by a few minor units from
  rounding the total travel time once.
- **A scene's setup and wrap time are not part of a move.** Only the closure's minutes are.
- **The closure's minutes are a lower bound on the quickest route** and are not tied to the cost
  of that route (shortest-paths.md, choice 1). That suits a charge that is purely by time.
- **The caller assembles the inputs** (the stated matrix, the rates). No code builds them from an
  instance yet.
