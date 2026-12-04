# Cost model

Rules for how the engine prices a schedule. Amounts are `Money` (`money.hpp`, see
[domain-model.md](domain-model.md#money-moneyhpp)): integer minor units plus a currency, never
floating point.

Status: `Money` (M4-01) and `CostBreakdown` (M4-02, below) exist, and the actor payment rules
(M4-04, [payment-rules.md](payment-rules.md)) price an actor's worked days into lines; the hold
rule (M4-05, [payment-rules.md](payment-rules.md#hold-pay-actor_hold_ruleshpp)) prices held days.
The drop-and-pickup decision (M4-06, `drop_and_pickup.hpp`, [below](#drop-and-pickup-decision-drop_and_pickuphpp))
exists, and so does company move costing (M4-08, `company_moves.hpp`, [below](#company-moves-company_moveshpp))
and overtime (M4-09, `overtime.hpp`, [below](#overtime-overtimehpp)).
Location fees (M4-10, `location_fees.hpp`, [below](#location-fees-location_feeshpp)) and the cost
evaluator that fills a breakdown from a whole schedule (M4-10, `cost_evaluator.hpp`,
[below](#full-schedule-cost-cost_evaluatorhpp)) exist. The `min_release_days` field of an actor does
not: the evaluator takes it from its profile.

## Cost breakdown (`cost_breakdown.hpp`)

A `CostBreakdown` is the monetary cost of a schedule as a list of lines, so a person can see what
a total is made of.

| Type | Meaning |
|------|---------|
| `CostComponent` | `ActorWorking`, `ActorHold`, `ActorPickupFee`, `Location`, `CompanyMove`, `Overtime` (stable values 0 to 5; names `ACTOR_WORKING` and so on) |
| `CostLine` | `component`, `resource_id`, `days` (a `DayRange`, one day is `[d, d+1)`), `amount` (`Money`), `note` (plain language) |
| `CostBreakdown` | one currency plus the lines, in the order they were added |
| `CostDiff` | before and after totals, the total delta, and the components and resources whose totals changed |

| Call | Result |
|------|--------|
| `add_line(spec)` | `Status`; the only way to make a line |
| `total()` | `Result<Money>`; zero for an empty breakdown |
| `total_for(component)`, `total_for_resource(id)` | `Result<Money>`; zero when there are no lines |
| `component_totals()` | one entry per component that has lines, in enumerator order |
| `resource_totals()` | one entry per resource that has lines, sorted by id |
| `add(a, b)`, `subtract(a, b)` | `Result<CostBreakdown>` |
| `diff(before, after)` | `Result<CostDiff>` |

### Choices to know about

1. **Money and penalties are never summed.** A breakdown holds `Money` and nothing else.
   Preference penalties are unitless points from soft constraints, not `Money`; they live in their
   own structure (a later ticket) and no function here takes or returns them. The API keeps the
   same split (`CostBreakdown.monetary` and `.penalties`, api-v0-draft.yaml), with no combined
   total.
2. **Money is only added through `add` from `money.hpp`.** Totals are computed on demand, never
   stored, and use the checked operations: an overflow is `InvalidArgument`, never a wrapped
   number. Joining two breakdowns adds no money, so `add(a, b)` cannot overflow; asking for the
   total of the result can.
3. **A line cannot be created with a mismatched currency.** A `CostLine` has a private
   constructor; the only way to make one is `CostBreakdown::add_line`, which rejects an amount
   not in the breakdown's currency (a zero too: zero is not a wildcard), an empty resource id, an
   empty day range and an unknown component. A rejected call leaves the breakdown unchanged.
   `add`, `subtract` and `diff` reject two breakdowns in different currencies.
4. **The resource id is the external id of what is charged.** The actor for the three actor
   components and for overtime, the location for `Location`, and the location the company moves
   **to** for `CompanyMove`. The breakdown does not know the instance and does not check the id
   exists.
5. **Negative amounts are allowed** (credits). `subtract(a, b)` is the lines of `a` followed by
   the lines of `b` negated, with the same component, resource, days and note, so every total of
   the result is the total of `a` minus the total of `b`. Negating the int64 minimum is an error.
6. **`diff` lists only what changed.** A component or resource whose total is the same in both
   is left out, even if its lines moved to other days. A resource that exists on one side only
   counts as zero on the other. Components come in enumerator order and resources by id, so the
   result is deterministic (ADR 0004). `delta` is always `after - before`.
7. **Per-component and per-resource totals add up to `total()`.** A component whose lines sum to
   zero is still listed; one with no lines is not.
8. **The component list is not the API's list yet.** The API draft's `MonetaryComponent` kinds
   (`CAST_LABOR`, `LOCATION_FEES`, `TRAVEL`, and so on) are coarser and differ in places; mapping
   from this breakdown to them is done at the API boundary, in a later ticket.

Payment rules, which price an actor's worked and held days into lines, are in
[payment-rules.md](payment-rules.md).

## Drop and pickup costing

**Drop and pickup costing.** A *gap* is a maximal run of consecutive shooting days, strictly between two days on which an actor is scheduled, on which that actor is not scheduled; its *length* is its number of days. Days before the actor's first scheduled day and after the last are in no gap and cost nothing. Each gap is priced on its own. The *hold cost* of a gap is its length times the actor's hold day rate. Releasing the actor for a gap is *permitted* only when `drop_and_pickup.allowed` is true and the gap's length is at least `drop_and_pickup.min_release_days` (an integer of at least 1; when absent it is 1, so any gap may be released). A gap for which release is not permitted costs its hold cost, and the actor is *held*. A gap for which release is permitted costs the lesser of the hold cost and the *pickup fee* (the amount `pickup_fee_ref` resolves to; an empty reference is a fee of 0). If the pickup fee is lower, the actor is *released*; otherwise, including when the two are equal, the actor is *held*. The pickup fee is charged once per released gap, whatever its length. The cost result records, for each gap, its length, whether it is held or released, and its amount, so that the decision can be shown and tested as well as the sum. The result depends only on the instance and the schedule. All amounts are integers in minor currency units; no floating point is used. *Worked check (proposal §7.7):* with hold rate 500, pickup fee 700 and `min_release_days` 3, Sam's 2-day gap in Option A is below the minimum and is held (2 × 500 = 1,000); Sam's 3-day gap in Option B is permitted and costs min(3 × 500, 700) = 700, released.

### Drop and pickup decision (`drop_and_pickup.hpp`)

`plan_drop_and_pickup(input)` applies the paragraph above to one actor. Decisions:
[ADR 0013](../adr/0013-drop-and-pickup-is-a-dynamic-program-over-working-days.md).

| Input (`DropAndPickupInput`) | Meaning |
|------------------------------|---------|
| `actor_id` | the resource of every line; not empty |
| `days_worked` | the actor's working days: valid, strictly increasing, each a shooting day |
| `shooting_days` | every day production shoots (the whole schedule's), valid, strictly increasing |
| `release_allowed`, `min_release_days` | `drop_and_pickup.allowed`; the minimum release length, at least 1 |
| `hold_day_rate`, `pickup_fee`, `restart_cost` | `Money`, one currency, not negative. The re-start cost is new in M4-06: charged with the pickup fee, once per released gap, 0 for none |

| Output | Meaning |
|--------|---------|
| `gaps` | one `GapDecision` per gap, in day order: the working days either side, the shooting `days`, `length`, `release_permitted`, `hold_cost`, `release_cost` (absent when not permitted), `choice` (`Hold` or `Release`) and `amount` |
| `total` | the sum of the amounts; 0 with no gap |
| `breakdown` | held gap: one `ACTOR_HOLD` line per shooting day, `[d, d + 1)`, at the hold rate. Released gap: one `ACTOR_PICKUP_FEE` line over `[first day, last day + 1)` for the pickup fee, and a second for the re-start cost when it is not 0. A released gap always has the fee line, even at 0, so the release is visible |
| `held_days()` | the shooting days of the held gaps |

- **The release cost of a gap** is `pickup_fee + restart_cost`, whatever the length. **The decision**
  is the paragraph above: release only when permitted and **strictly** cheaper than `length *
  hold_day_rate`; a tie is held. A gap with no shooting day in it is not a gap and has no decision.
- **The program** is over the working days: the cheapest cost of the first `g` gaps is the cheapest
  cost of the first `g - 1` plus the cheaper legal option for gap `g`. Gaps do not affect each
  other, so this equals the sum of the per-gap minima; it is tested against every hold-or-release
  combination for gaps of up to 8 days.
- **Errors:** `InvalidArgument` for an empty actor id, `min_release_days` below 1, a negative
  amount, amounts in two currencies, days that are invalid or not strictly increasing, a working
  day that is not a shooting day, and any hold cost, release cost or total that does not fit in
  int64. Bad input is refused even when the actor has no gap.
- **Use the hold lines or the `actor_hold` rule, not both.** The breakdown's `ACTOR_HOLD` lines and
  the `actor_hold` rule ([payment-rules.md](payment-rules.md#hold-pay-actor_hold_ruleshpp)) price
  the same days; a caller that prices holds through the rule passes `held_days()` as
  `ActorWork::days_held` and keeps only the pickup lines of this breakdown.
- **Not done yet:** the hold cost is `length * rate`, not the hold rule's price (see "Open"
  below), and `min_release_days` and the re-start cost are not in the instance JSON or on `Actor`.

### How this meets the money rules

- Hold rate, pickup fee and every sum are `Money` in one currency. Mixing currencies is an error
  (`InvalidArgument`), not a conversion.
- `length × hold rate` is `multiply(rate, length)`, and sums are `add`. Both are overflow-checked,
  so a cost that does not fit in int64 is an error and never wraps.
- Everything here is integer; no step needs `divide`.

### Decisions this rests on

1. **`min_release_days` is a contract parameter.** It is the only way to reproduce every number in
   proposal §7.7 while the evaluator stays a pure function of the instance and the schedule.
   For §7.7 it must satisfy 2 < N <= 3, so 3 is the only value that works.
2. **Not yet confirmed with practitioners.** A reviewer will read N = 3 as fitted to the example
   unless a practitioner confirms that real contracts have a minimum release length. If they say
   no, the fallback is to make hold or release a declared decision priced as declared (the
   schedule format changes, ADR 0003 and the API with it), not to rewrite §7.7 with a minimising
   evaluator.
3. **A gap counts shooting days.** This makes no difference in §7.7 (D1 to D5 are consecutive)
   but it does for real calendars with non-working days. To be confirmed.

### Open: the hold cost of a gap once hold pay has tiers

The paragraph above prices a held gap as `length * hold day rate`. The hold rule (M4-05) can price
the same days differently: a threshold makes the days of a run beyond `N` cost the tier rate, and a
held day outside the contract window costs nothing. With no threshold and the gap inside the
contract the two are the same number, so the worked values below do not change.

M4-10 does not change the program. The evaluator
([ADR 0016](../adr/0016-the-schedule-cost-is-assembled-from-a-pricing-profile-and-every-priced-thing-is-counted-once.md))
prices held days through the hold rule, passes the program the flat hold cost (0 when the hold is
unpaid), and **refuses a tiered hold rule on an actor who may be released** (`InvalidArgument`)
instead of deciding on the wrong comparison. Pricing the program's hold cost through the rule, so
that the two can be combined, is still open (`TODO(M4-NEW)`).

### Why the evaluator may not simply take the cheaper of hold and pickup everywhere

If "cheaper of hold and pickup" applied to every gap, the hold-rate paragraph of §7.7 would be
false for any fee: A = 18,000 + min(2r, 700) and B = 20,300 + min(3r, 700), so B − A is never
below 2,300 and B never becomes cheaper. `min_release_days` is what keeps Option A's 2-day gap
held.

### Worked values (tests)

The non-actor lines come to 18,000 in A and 20,300 in B. Hold rate 500 and pickup fee 700 unless
stated.

| Case | Hand computation | Expected |
|------|------------------|----------|
| §7.7 as printed | A: 18,000 + 1,000; B: 20,300 + 700 | A 19,000, B 21,000 |
| Hold rate 1,499 | A: 18,000 + 2,998; B: 21,000 | A 20,998, so A cheaper by 2 |
| Hold rate 1,500 | A: 18,000 + 3,000; B: 21,000 | tie at 21,000 |
| Hold rate 1,501 | A: 18,000 + 3,002; B: 21,000 | A 21,002, so B cheaper by 2 |
| `min_release_days` 2 | A's gap is permitted: min(1,000, 700) | A 18,700, released |
| `min_release_days` 4 | B's 3-day gap is not permitted: 1,500 held | B 21,800 |
| Hold rate 233 / 234 in B | 3 × 233 = 699 < 700; 3 × 234 = 702 > 700 | B 20,999 held / B 21,000 released |
| Tie: fee 1,500, rate 500 | hold 1,500 = fee, tie goes to hold | B 21,800, decision *held* |

The tie row only works if the test asserts the recorded decision as well as the amount, because
the amount is the same either way.

### Changes to proposal §7.7

- Add "release only for gaps of 3 or more days" to the Setup rates.
- Change the Option A hold row to "2 hold days × 500 = 1,000 (2 days is below the 3-day minimum
  for release)".

## Company moves (`company_moves.hpp`)

A *company move* happens when two consecutive scenes on the same day are at different locations.
It costs the travel time between the two locations, taken from the travel **closure**
([shortest-paths.md](shortest-paths.md)), converted to a charge by a rate per hour, plus a fixed
charge per move. Decisions: [ADR 0014](../adr/0014-company-moves-are-priced-from-the-closure-by-an-hourly-rate-plus-a-fixed-charge.md).

    move amount = round_half_up(rate_per_hour * travel_minutes / 60) + fixed_charge

`CompanyMoveCosting::create(stated_matrix, rates)` closes the matrix once and keeps the closure;
`price(schedule, instance)` prices every move of a schedule.

| Input | Meaning |
|-------|---------|
| `stated_matrix` | a `TravelMatrix`; closed under shortest paths inside `create`, so a shorter indirect route is the one priced and a pair that is only routable through a third location is priced, not missing |
| `CompanyMoveRates::rate_per_hour` | `Money`, minor units per hour of travel, not negative. 0 is a free journey |
| `CompanyMoveRates::fixed_charge` | `Money`, charged once per move, not negative. 0 is none. Same currency as the rate |
| `schedule`, `instance` | the schedule and the instance it is for; scene locations and external ids come from the instance |

| Output | Meaning |
|--------|---------|
| `moves` | one `CompanyMove` per move, by day then running order: `day`, `from_scene`, `to_scene`, `from_location`, `to_location`, `travel_minutes`, `travel_charge`, `fixed_charge`, `amount` |
| `total` | the sum of the amounts; 0 with no move |
| `breakdown` | one `COMPANY_MOVE` line per move over `[d, d + 1)`, charged to the location moved **to**, with the move's amount and a note giving the day, locations, scenes and minutes. The lines sum to `total` |

- **What is a move.** Two neighbouring slots of one day whose scenes have different locations.
  Two scenes at one location are not a move. The last scene of a day and the first of the next
  are on different days and are never a pair. A leg of 0 minutes between different locations is
  still a move and pays the fixed charge. A free move (rate 0 and fixed charge 0) still has its
  line, at 0, so the move is visible.
- **The closure supplies the minutes.** Travel is directional, so A to B and B to A are priced
  separately. Only the **duration** is used: the leg's own `cost` and the matrix's currency are
  ignored, and the plan is in the currency of the rates.
- **No route is an error, never zero.** If the closure has no route from one location to the
  other, `price` returns `NotFound` and no plan. The whole schedule is scanned: the message
  says how many moves cannot be priced and the context names the first (day, locations, scenes).
  A move that can be priced does not hide one that cannot.
- **Rounding.** Half up, once per move, on `rate * minutes / 60`; the fixed charge is added after.
  With 1,000 per hour: 7 minutes is 116.67, so 117; 1 minute is 16.67, so 17; with 1 per hour,
  30 minutes is a tie, 0.5, so 1.
- **Errors.** `InvalidArgument` for a negative rate or fixed charge, rates in two currencies,
  whatever `travel_closure` reports, a schedule with a different number of scenes than the
  instance, a matrix that does not cover exactly the instance's locations, and any charge, amount
  or total that does not fit in int64 (never wrapped; `rate * minutes` must fit even when the
  quotient would). `NotFound` for no route, as above.
- **Not the soft constraint.** `COMPANY_MOVES` in [constraints.md](constraints.md) is a unitless
  preference penalty. This is the monetary line; nothing here reads or produces a penalty.
- **Not done yet:** the rates and the travel matrix are inputs; they are not in the instance JSON
  or on `ProblemInstance` (`TODO(M4-NEW)`); the evaluator takes them from its `CostProfile`
  ([below](#full-schedule-cost-cost_evaluatorhpp)). A move does not include setup or wrap time at
  either location.

### Worked values (tests)

USD, rate 1,200 per hour (20 per minute), fixed charge 500. Stated travel, both directions:
STUDIO-PARK 30 min, PARK-DOCKS 45 min, STUDIO-DOCKS 120 min, so the closure's STUDIO-DOCKS is
30 + 45 = 75. ISLAND is joined to nothing.

| Case | Hand computation | Expected |
|------|------------------|----------|
| No moves: STUDIO, STUDIO, STUDIO; and a one-scene day | no pair at different locations | 0, no lines |
| One move: STUDIO, PARK | 30 * 20 + 500 = 600 + 500 | 1,100 |
| Three moves: STUDIO, PARK, DOCKS, PARK | 1,100 + (45 * 20 + 500 = 1,400) + 1,400 | 3,900 |
| Last scene of day 0 at STUDIO, first of day 1 at DOCKS | different days, not a pair | 0 |
| STUDIO, DOCKS (stated 120, closure 75) | by closure: 75 * 20 + 500; stated would be 2,900 | 2,000 |
| STUDIO-DOCKS not stated, only via PARK | route exists: 75 * 20 + 500 | 2,000, not an error |
| STUDIO, ISLAND | no route | `NotFound`, names day, STUDIO, ISLAND |
| One-way road, PARK to STUDIO 50 min | STUDIO to PARK 1,100; PARK to STUDIO 50 * 20 + 500 = 1,500 | 2,600 |

## Overtime (`overtime.hpp`)

A shooting day has a *regular day* from the production calendar. Minutes beyond it are overtime.
Overtime is **money**: each actor on call beyond the regular day is charged their own hourly rate
times the overtime minutes times their own multiplier, as an `OVERTIME` line of a `CostBreakdown`.
It is never also a penalty. Decisions: [ADR 0015](../adr/0015-overtime-is-priced-per-actor-day-beyond-the-calendars-regular-day.md).

    regular day     = day_capacity_minutes(day) + meal_minutes_for_day(day)
    day overtime    = max(0, worked_minutes - regular day)
    actor overtime  = max(0, actor's on-call minutes - regular day)
    amount          = round_half_up(rate_per_hour * actor overtime * multiplier_percent / 6000)

6000 is 60 minutes times 100 percent.

`compute_day_overtime(schedule, calendar)` measures the days. `OvertimeCosting::create(currency,
terms)` keeps each actor's terms; `price(schedule, instance)` returns an `OvertimePlan`.

| Input | Meaning |
|-------|---------|
| `worked_minutes` of a day | first slot start to last slot end, in minutes, gaps (and the meal) included; the order of the slots does not matter |
| regular day | the calendar's capacity plus the meals taken that day (the capacity is net of meals, the span is not), so a cap `max_daily_working_minutes` shortens it |
| `ActorOvertimeTerms::hourly_rate` | `Money`, minor units per hour, not negative, in the costing's currency. 0 keeps a zero line |
| `ActorOvertimeTerms::multiplier_percent` | whole percentage, at least 100: 150 is time and a half, 100 is straight time |

| Output | Meaning |
|--------|---------|
| `days` | one `DayOvertime` per day with a slot, in day order: `day`, `worked_minutes`, `limit_minutes` (the regular day), `overtime_minutes` |
| `actors` | one `ActorOvertime` per actor and day in overtime, by day then actor index: `on_call_minutes`, `overtime_minutes`, `amount`. An actor not in overtime has no entry |
| `total` | the sum of the amounts; 0 with nobody in overtime |
| `breakdown` | one `OVERTIME` line per entry of `actors`, over `[d, d + 1)`, charged to the actor's external id, with a note giving the minutes, the regular day and the percentage. Only `OVERTIME` lines: the regular day's pay is the working-day rule's |

- **A day beyond the calendar's limits is not priced.** A shooting day the calendar does not work,
  or one longer than the regular day plus `overtime_limit_minutes`, makes both functions return
  `ConstraintViolation` and no plan. The whole schedule is scanned: the message gives how many
  days break a limit and the context names the first. A day that reaches the limit exactly is
  allowed. A hard constraint is not turned into a cost.
- **Each actor is measured on their own span,** first start to last end of their scenes that day,
  against the **day's** regular length. An actor who wraps early pays nothing when the day runs
  over; a day can be over with nobody in overtime, or with no actor, and then costs nothing.
- **No terms for an actor in overtime is `NotFound`, never free.** The whole schedule is scanned:
  the message gives how many actor-days cannot be priced and the context names the first. An actor
  not in overtime needs no terms.
- **Rounding.** Half up, once per actor and day. Rate 1,001 at 150 percent for 20 minutes is
  500.5, a tie, so 501; two such days are 501 + 501 = 1,002.
- **Errors.** `InvalidArgument` for a negative rate, a rate in another currency, a multiplier
  below 100, an invalid actor index, a schedule with a different number of scenes or days than the
  instance, and any product or total that does not fit in int64 (never wrapped or clamped).
  `AlreadyExists` for two terms for one actor. `NotFound` for a term whose actor the instance does
  not have, and as above.
- **Counted once.** `OvertimePlan::total` is money and joins the actor's other lines through
  `add` on `CostBreakdown`; it has no penalty part. An actor who has terms here must have a
  `flat_daily` working-day rule ([payment-rules.md](payment-rules.md)): `hourly` already pays every
  minute on call at straight time and `hourly_overtime` prices overtime itself, so either would
  pay the same minutes twice. The soft constraint `OVERTIME` ([constraints.md](constraints.md))
  must not score minutes this plan prices.
- **Not done yet:** the terms are an input, not on `ProblemInstance` or in the instance JSON
  (`TODO(M4-NEW)`). The evaluator checks the working-day rule of an actor who has terms
  ([below](#full-schedule-cost-cost_evaluatorhpp)); the soft constraint `OVERTIME` is not scored
  until v0.5, and must then stay off priced minutes. One regular day, the calendar's, applies to
  every actor; one percentage applies to all of an actor's overtime (no tiers).

### Worked values (tests)

USD, rates in minor units. Regular day Monday to Friday 08:00 to 16:00 = [480, 960), so 480
minutes, no meal, no cap, at most 120 minutes of overtime (a day may be 600 minutes long). ANN is
6,000 an hour (100 a minute) at 150 percent; BOB is 3,600 an hour (60 a minute) at 200 percent.

| Case | Hand computation | Expected |
|------|------------------|----------|
| Under the limit: ANN [480, 900) | 900 - 480 = 420 < 480 | overtime 0, no line |
| Exactly at it: [480, 960) | 960 - 480 = 480 = 480 | overtime 0, no line |
| One minute over: [480, 961) | 481 - 480 = 1; 6000 * 1 * 150 / 6000 | 1 minute, 150 |
| 90 minutes over: ANN [480, 1050) | 570 - 480 = 90; 6000 * 90 = 540,000; * 150 = 81,000,000; / 6000 | 90 minutes, 13,500 |
| Two actors, one 90-minute day | ANN 13,500; BOB 3,600 * 90 * 200 / 6000 = 64,800,000 / 6000 = 10,800; 13,500 + 10,800 | 24,300, lines ANN then BOB |
| Own hours only: S0 ANN and BOB [480, 780), S1 ANN [780, 1050) | day 570, 90 over; ANN on call 570, 90 over; BOB on call 300 < 480 | ANN 13,500; BOB no line |
| Day over, nobody over: S0 ANN [480, 780), S1 BOB [780, 1050) | day 570, 90 over; ANN 300 and BOB 270, both < 480 | day 90, total 0 |
| Meal: 60-minute lunch at 12:00 | capacity 480 - 60 = 420; regular day 420 + 60 = 480; [480, 960) is regular, [480, 1050) is 90 over | 0; 90 minutes |
| Daily cap 360 | regular day min(480, 360) = 360; [480, 840) = 360; [480, 960) = 480 - 360 | 0; 120 minutes |
| At the overtime limit: [480, 1080) | 600 = 480 + 120 | allowed, 120 minutes |
| One minute past it: [480, 1081) | 601 > 600 | `ConstraintViolation`, names `day=0` |
| Saturday slot [480, 540) | the calendar has no hours that day | `ConstraintViolation`, names `day=5` |
| Rounding: rate 1,001 at 150 percent, [480, 980) | 500 - 480 = 20; 1,001 * 20 * 150 / 6000 = 3,003,000 / 6000 = 500.5 | 501 per day; 1,002 for two |
| The longest day: 24-hour calendar, cap 1,380, [0, 1440) | 1,440 - 1,380 = 60; 6000 * 60 * 150 / 6000 = 54,000,000 / 6000 | 9,000 |
| Counted once: ANN on `flat_daily` 50,000 and 90 minutes over | 50,000 + 13,500 | 63,500 in total; `OVERTIME` 13,500 once |

## Location fees (`location_fees.hpp`)

A location is paid **one flat fee for every shooting day on which at least one scene is shot
there**, whatever the number or length of the scenes. The charge is a `LOCATION` line, money only.
Decisions: [ADR 0016](../adr/0016-the-schedule-cost-is-assembled-from-a-pricing-profile-and-every-priced-thing-is-counted-once.md).

`LocationFees::create(currency, fees)` keeps each location's fee (`LocationFee`: `location`,
`fee_per_day`); `price(schedule, instance)` returns a `LocationFeePlan`.

| Output | Meaning |
|--------|---------|
| `charges` | one `LocationDayCharge` (`day`, `location`, `amount`) per location and day used, by day then location index |
| `total` | the sum of the amounts; 0 with no scene |
| `breakdown` | one `LOCATION` line per charge over `[d, d + 1)`, charged to the location's external id. A fee of 0 still has its line, so the use is visible |

- **Errors.** `InvalidArgument` for an invalid location index, a negative fee, a fee in another
  currency, a schedule with another number of scenes or days than the instance, and a total that
  does not fit in int64. `AlreadyExists` for two fees for one location. `NotFound` for a fee for a
  location the instance does not have, and for a used location with no fee (never free): the
  message says how many location-days cannot be priced and the context names the first.
- A scene that is not placed is not charged here; refusing a partial schedule is the evaluator's job.
- The fee is not in the instance JSON or on `Location` (`rate_card_ref` is unresolved): it is an
  input, like the move rates.

### Worked values (tests)

USD; STUDIO 5000, PARK 3200, DOCKS 2000 a day.

| Case | Hand computation | Expected |
|------|------------------|----------|
| three scenes at STUDIO on one day | one fee per location and day, not 3 * 5000 | 5,000 |
| STUDIO on days 0, 2 and 4 | 3 * 5000 | 15,000 |
| day 0 STUDIO + PARK, day 1 PARK + DOCKS, day 3 STUDIO | 8200 + 5200 + 5000 | 18,400 in 5 lines |
| a free location | fee 0 | a line of 0 |

## Full schedule cost (`cost_evaluator.hpp`)

`cost(problem, constraints, schedule, profile)` prices a **complete** schedule into a
`ScheduleCost`: a `CostBreakdown` (money) and a `PenaltyTotal` (unitless points), never added
together. Decisions: [ADR 0016](../adr/0016-the-schedule-cost-is-assembled-from-a-pricing-profile-and-every-priced-thing-is-counted-once.md).

A `CostProfile` holds the prices, because the instance carries none. `CostProfile::create(spec)`
checks it and closes the travel matrix once; the profile is read-only and may be shared.

| `CostProfile::Spec` | Meaning |
|---------------------|---------|
| `currency`, `registry` | the currency of every amount; the payment rules the configs were loaded with |
| `actors` | one `ActorPricing` per actor with a scene: `working` and `hold` configs, `pickup_fee`, `restart_cost`, `min_release_days` (at least 1), and optional `overtime` (hourly rate, whole-percentage multiplier of at least 100) |
| `locations` | `LocationFee`s |
| `travel`, `move_rates` | the stated travel matrix and the move rates |

| Part of the cost | Priced by | Lines |
|------------------|-----------|-------|
| worked days | the working-day rule in `working`, from the scene times of each worked day | `ACTOR_WORKING` (and `OVERTIME` for a rule that prices its own) |
| held days | the `actor_hold` rule, for the days the drop-and-pickup program holds | `ACTOR_HOLD` |
| released gaps | the program's pickup fee and re-start cost | `ACTOR_PICKUP_FEE` |
| locations, moves | `LocationFees`, `CompanyMoveCosting` | `LOCATION`, `COMPANY_MOVE` |
| overtime of an actor with terms | `OvertimeCosting` | `OVERTIME` |

Lines come in this order: per actor by index (working, hold, pickup), then location fees, company
moves, overtime.

- **Hold or release.** A gap is the shooting days of the whole schedule strictly between two of an
  actor's working days. The program decides with the flat hold cost `length * hold_day_rate`, or 0
  when the hold is unpaid, release permitted by the instance's `drop_and_pickup.allowed` and the
  profile's `min_release_days`. Its hold lines are **not** copied: the hold rule prices the held
  days. A tiered hold rule on an actor who may be released is `InvalidArgument`
  ([Open](#open-the-hold-cost-of-a-gap-once-hold-pay-has-tiers)).
- **Overtime is counted once.** With terms, the calendar prices it and the working rule must not:
  `create` refuses terms with `hourly` or `hourly_overtime`, and `cost` refuses a working rule that
  returns an `OVERTIME` line for such an actor. Without terms the working rule must price it
  (`hourly` pays every minute, `hourly_overtime` has its own line); `create` refuses no terms with
  any other rule, because the overtime would be free.
- **Errors, in the order they are found, with nothing returned.** `InvalidArgument`: the schedule is
  not for the instance. `ConstraintViolation`: a scene is not placed (all named), or a day the
  calendar does not work or past its overtime limit. `NotFound`: an actor with a scene and no
  pricing (counted, first named). Then `InvalidArgument` for a tiered hold with release, a rule that
  refuses an actor's days, an overtime paid twice, and a matrix that does not cover the instance;
  `NotFound` for a used location with no fee, a pricing or fee for an actor or location the instance
  lacks, and a move with no route; `InvalidArgument` for a line or the total that does not fit in
  int64 (a total of exactly int64 max is accepted).
- **`create` errors.** `InvalidArgument`: a null registry, an invalid index, a negative amount, an
  amount or config in another currency, `min_release_days` below 1, a multiplier below 100, a hold
  config that is not `actor_hold`, overtime not priced exactly once, bad move rates or an
  unclosable matrix. `AlreadyExists`: two pricings for one actor or two fees for one location.
- **Not checked here:** the other hard constraints (the validator's), and the soft constraints,
  which are not scored until v0.5, so the penalty is empty.

### Worked values (tests)

The main scenario, USD. Calendar Monday to Friday 08:00 to 16:00, at most 120 minutes overtime.
Rates: ANN flat 60,000 a day (hold 10,000; pickup 4,000 + re-start 2,000; may be released), BOB
hourly 5,000 with a minimum call of 8 hours (hold 7,500; may not be released), CAL flat 50,000
(overtime 6,000 an hour at 150 percent). Fees STUDIO 5,000, PARK 3,200, DOCKS 2,000. Moves 1,200 an
hour plus 500; STUDIO-PARK 30 min, PARK-DOCKS 45 min. Scenes: S0 STUDIO and S1 PARK (ANN, BOB) on
day 0, S2 PARK and S3 DOCKS (CAL) on day 1 over [480, 1050), S4 STUDIO (ANN, BOB) on day 2.

| Component | Hand computation | Amount |
|-----------|------------------|-------:|
| `ACTOR_WORKING` | ANN 2 * 60,000; BOB 2 * (5,000 * 480 / 60 = 40,000); CAL 50,000 | 250,000 |
| `ACTOR_HOLD` | BOB, day 1 (1 gap day, not released) | 7,500 |
| `ACTOR_PICKUP_FEE` | ANN, day 1: hold 10,000 > release 4,000 + 2,000 | 6,000 |
| `LOCATION` | 8,200 + 5,200 + 5,000 | 18,400 |
| `COMPANY_MOVE` | 30 * 20 + 500 = 1,100; 45 * 20 + 500 = 1,400 | 2,500 |
| `OVERTIME` | CAL on call 570 - 480 = 90 min: 6,000 * 90 * 150 / 6,000 | 13,500 |
| **Total** | | **297,900** |

| Variation | Hand computation | Total |
|-----------|------------------|------:|
| ANN may not be released | 297,900 - 6,000 + 10,000 | 301,900 |
| `min_release_days` 2 (gap of 1 day) | held, as above | 301,900 |
| ANN's hold rate 5,999 / 6,000 / 6,001 | held 5,999; tie 6,000 is held; released at 6,001 | ANN 125,999 / 126,000 / 126,000 |
| ANN's hold unpaid | 297,900 - 6,000 | 291,900 |
| day 1 ends at 1080 (600 min, the limit) | CAL 120 min over: 6,000 * 120 * 150 / 6,000 = 18,000 | 302,400 |
| day 1 ends at 1081 | 601 min > 600 | `ConstraintViolation` |
| weekend gap: ANN Thu and Mon, CAL Fri, ANN hold rate 4,000 | gap is 1 shooting day: held 4,000; 120,000 + 4,000 + 50,000 + 15,000 | 189,000 |
| tiered hold 10,000 then 20,000 after day 1, two-day gap, no release | 10,000 + 20,000; 120,000 + 30,000 + 100,000 + 20,000 | 270,000 |
