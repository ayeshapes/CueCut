# Cost model

Rules for how the engine prices a schedule. Amounts are `Money` (`money.hpp`, see
[domain-model.md](domain-model.md#money-moneyhpp)): integer minor units plus a currency, never
floating point.

Status: `Money` (M4-01) and `CostBreakdown` (M4-02, below) exist, and the actor payment rules
(M4-04, [payment-rules.md](payment-rules.md)) price an actor's worked days into lines; the hold
rule (M4-05, [payment-rules.md](payment-rules.md#hold-pay-actor_hold_ruleshpp)) prices held days.
The drop-and-pickup decision (M4-06, `drop_and_pickup.hpp`, [below](#drop-and-pickup-decision-drop_and_pickuphpp))
exists. The cost evaluator that fills a breakdown from a whole schedule does not, and neither does
the `min_release_days` field of an actor: the decision takes it as an input.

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
held day outside the contract window costs nothing. When the evaluator is written, the *hold cost*
that it compares with the pickup fee, and the amount it records for a held gap, must be the hold
rule's price for that gap's days, not `length * rate`; otherwise a tiered contract would be released
or held on the wrong comparison. With no threshold and the gap inside the contract the two are the
same number, so the worked values below do not change. This needs a ticket; none is named yet.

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
