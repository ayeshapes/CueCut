# Payment rules

How an actor's pay is described and priced. A payment rule turns a JSON config and the days an
actor works and is held into cost lines ([cost-model.md](cost-model.md)). Rules are pluggable:
adding one needs no change to the registry, the loader or anything that prices an actor.

Status: the interface, the registry and the config loader exist (M4-03), three actor
working-day rules ship (M4-04, [below](#rules-that-ship-actor_payment_ruleshpp)): `flat_daily`,
`hourly` and `hourly_overtime`, and one hold rule, `actor_hold` (M4-05,
[below](#hold-pay-actor_hold_ruleshpp)). How an actor points at its configs (`rate_card_ref`) is a
later ticket.

## Types (`payment_rule.hpp`, `payment_rule_registry.hpp`)

| Type | Meaning |
|------|---------|
| `PaymentRule` | abstract. `type()`, `validate(config)`, `cost(config, work)`. A rule is stateless and read-only |
| `PaymentRuleRegistry` | rules keyed by type string: `add`, `find`, `types`, `load_config`, `cost` |
| `PaymentConfig` | a config that passed validation: `type()`, `currency()`, `json()` and typed reads (`amount`, `integer`, `text`, `flag`) |
| `PaymentConfigResult` | a `PaymentConfig` or a `PaymentConfigError` |
| `PaymentConfigError` | `code`, `field`, `message` |
| `FieldSpec`, `FieldKind` | how a rule declares a field: `String`, `Integer`, `Boolean`, `Amount` |
| `ActorWork` | `actor_id`, `days_worked`, `days_held`, and optionally `scene_times` (one `ActorDayScenes`, a day and its scene `Interval`s, per worked day) and the contract window `contract_start`, `contract_stop` (each an optional `DayIdx`, inclusive) |

## The config

A JSON object. Two fields belong to every rule, the rest to the rule:

```json
{ "type": "daily", "currency": "USD", "day_rate": 50000 }
```

- `type`: a string naming a registered rule. Matched exactly, case included.
- `currency`: a supported ISO 4217 code ([domain-model.md](domain-model.md#money-moneyhpp)).
  Every amount in the config is integer **minor units** in this one currency, so a rule can never
  be given amounts in two currencies.
- The rule's fields, declared as `FieldSpec`s. `Amount` is an integer `>= 0`; `Integer` is any
  int64; nothing is coerced (`5.0` is not an integer, `"5"` is not a number, `null` is not
  "absent").

Loading is strict, like the instance JSON: a field the rule does not declare is refused rather
than ignored, so a misspelled optional field cannot silently price at the default.

## Config errors

Each problem has its own code and names the field. The code and field are what to branch on;
the message is for people and is not stable.

| Code | Value | Name | When | Field |
|------|------:|------|------|-------|
| `UnknownType` | 1 | `UNKNOWN_RULE_TYPE` | `type` names no registered rule | `type` |
| `MissingField` | 2 | `MISSING_FIELD` | a required field is absent (`type`, `currency`, or the rule's) | the field |
| `WrongType` | 3 | `WRONG_TYPE` | a field is not the kind declared; the config is not an object | the field, or `$` |
| `NegativeAmount` | 4 | `NEGATIVE_AMOUNT` | an `Amount` field is below zero | the field |
| `InvalidValue` | 5 | `INVALID_VALUE` | a `currency` that is not a supported code; an integer beyond int64 | the field |
| `UnknownField` | 6 | `UNKNOWN_FIELD` | a key the rule does not declare | the key |

The first problem is the one reported, in this order: the config is an object, `type`, then the
rule's checks (`currency`, then the rule's fields in declaration order, then undeclared keys).
Codes are stable: never renumber, reuse or remove one; add new ones at the end.

### Why these are not `StatusCode`s

A `StatusCode` is mirrored in the API contract (`code`, `code_value`, the HTTP mapping) and in the
generated web types, so adding four for one subsystem would widen a public contract. These codes
live in `PaymentConfigErrorCode`. `PaymentConfigError::to_status()` (and `PaymentConfigResult::
status()`) gives an `InvalidArgument` `Status` whose context is `payment config: <field>`, which is
what a caller that wants only a `Status` uses. If the API needs to show the sub-code, it maps it
at the boundary.

## Costing

`PaymentRuleRegistry::cost(config, work)` is the evaluator: it finds the rule for
`config.type()` and calls `PaymentRule::cost`. It names no concrete rule.

- `ActorWork` lists must be valid days, **strictly increasing**, and a day is not both worked and
  held. A day in neither is unpaid: before the first, after the last, or released. Anything else
  is `InvalidArgument`.
- `scene_times`, when not empty, is checked for every rule: entries strictly increasing by day,
  each day in `days_worked`, each with at least one scene, and the scenes of a day non-empty, in
  order and not overlapping (touching is fine). Anything else is `InvalidArgument`. A rule that
  pays by the day ignores it; a rule that pays by the hour needs an entry for every worked day.
- `contract_start` and `contract_stop`, when set, are checked for every rule: each a valid day, and
  the stop not before the start (equal is a one-day contract). Anything else is `InvalidArgument`.
  Both ends are inclusive and either may be absent, as in `Actor`. The window is for rules whose
  terms depend on the contract (the hold rule); the pay rules do not check that worked days are
  inside it, because that is a hard constraint for the validator.
- A rule returns a `CostBreakdown` in the config's currency, with the actor's id as the resource.
  A breakdown in another currency is an `Internal` error (a bug in the rule), not converted.
- Pickup fees are not a payment rule's job: they come from the drop-and-pickup costing
  ([cost-model.md](cost-model.md)).
- Money is only added through `money.hpp`, so a rule's overflow is an `InvalidArgument` error and
  never a wrapped number.

## Rules that ship (`actor_payment_rules.hpp`)

`register_actor_payment_rules(registry)` adds all three, or none: `AlreadyExists` when any of the
three types is taken. Amounts are integer minor units, hours are whole hours, the multiplier is an
integer percentage. Decisions: [ADR 0011](../adr/0011-actor-day-pay-is-priced-from-on-call-minutes.md).

| Type | Fields (all required) | Pays |
|------|-----------------------|------|
| `flat_daily` | `day_rate` (amount) | `day_rate` for every worked day, whatever the hours |
| `hourly` | `hourly_rate` (amount), `min_call_hours` (0 to 24) | the hours on call, at least the minimum call |
| `hourly_overtime` | `hourly_rate`, `min_call_hours`, `overtime_threshold_hours` (0 to 24), `overtime_multiplier_percent` (>= 100) | as `hourly`, with the minutes above the threshold at `percent` of the rate |

A config problem is one of the six codes above. Besides the schema errors, a value out of range is
`InvalidValue` on that field: hours outside 0 to 24, a `min_call_hours` above
`overtime_threshold_hours`, a multiplier below 100.

### Hours

Hours come from the scene times of `ActorWork`, which are the `Slot` start and end minutes of the
actor's scenes. For one worked day:

```
on call = end of the last scene - start of the first scene      (minutes, gaps included)
```

Scenes 09:00 to 11:00 and 13:00 to 19:00 (`[540, 660)` and `[780, 1140)`) are `1140 - 540 = 600`
minutes, 10 hours, not `120 + 360 = 480`. A worked day with no entry in `scene_times` is
`InvalidArgument` for the hourly rules; hours are never guessed. Held days are not paid by any of
these rules (see [Hold pay](#hold-pay-actor_hold_ruleshpp)).

### Formulas

For one worked day with `span` minutes on call, `min_call = min_call_hours * 60` and
`limit = overtime_threshold_hours * 60` (for `hourly`, a limit no day reaches):

```
over   = max(0, span - limit)                     minutes of overtime
billed = max(min(span, limit), min_call)          straight-time minutes

straight pay = rate * billed / 60                 one line, ACTOR_WORKING
overtime pay = rate * over * percent / 6000       one line, OVERTIME, only when over > 0
```

Each amount is the exact product (overflow is `InvalidArgument`, never wrapped) divided once with
`RoundingMode::HalfUp`: nearest minor unit, an exact tie rounds up. Every amount is rounded on its
own, per day, and the rounded amounts are added, so two days of 2 minutes at rate 1000 are
`33 + 33 = 66`, not `round(4000 / 60) = 67`. A day exactly at the limit has no overtime. A rule
returns one line per amount, each for the single day `[d, d + 1)` and with the actor as the
resource, in day order; a flat day is one `ACTOR_WORKING` line. A day at the very last day index
(`2^31 - 1`) has no one-day range and is `InvalidArgument`.

### Worked examples

All in USD minor units, rate `5000` ($50.00 an hour), `min_call_hours` 8; the overtime rule has
threshold 8 and percent 150.

| Case | Arithmetic | Pay |
|------|------------|----:|
| flat day, `day_rate` 50000 | one worked day | 50000 |
| hourly, 8 h day (480 min) at minimum call | `5000 * 480 / 60` | 40000 |
| hourly, 5 h day (300 min), under the minimum | billed 480: `5000 * 480 / 60` | 40000 |
| overtime, 10 h day (600 min) | straight `5000 * 480 / 60 = 40000`; over 120 min: `5000 * 120 * 150 / 6000 = 15000` | 55000 |
| overtime, day exactly at the threshold (480 min) | over `= 0`, no OVERTIME line | 40000 |
| overtime, 481 min | over 1 min: `5000 * 1 * 150 / 6000 = 125` | 40125 |
| no worked days | no lines | 0 |

Rounding, rate 1001: 30 min is `1001 * 30 / 60 = 500.5`, a tie, so 501. Overtime at 150%, 20 min:
`1001 * 20 * 150 / 6000 = 500.5`, so 501.

## Hold pay (`actor_hold_rules.hpp`)

`register_actor_hold_rules(registry)` adds one rule type, `actor_hold`: `AlreadyExists`, with the
registry unchanged, when the type is taken. It is its own function so that what
`register_actor_payment_rules` adds stays three. Decisions:
[ADR 0012](../adr/0012-hold-pay-is-a-separate-rule-priced-per-hold-day.md).

An actor's pay is two configs priced separately and added: a working-day rule, which pays worked
days and skips held ones, and `actor_hold`, which pays held days and skips worked ones. Nothing is
paid twice, and `add(working, holding)` ([cost-model.md](cost-model.md)) is the actor's total.

| Field | Kind | Meaning |
|-------|------|---------|
| `paid` | boolean, required | whether a hold is paid at all. `false` costs nothing and makes no lines |
| `hold_day_rate` | amount, required | one hold day, in minor units. Required even when `paid` is `false` |
| `threshold_days` | integer >= 1, optional | `N`: the hold days of a run after the `N`-th pay the tier rate |
| `threshold_day_rate` | amount, optional | the tier rate per hold day beyond `N` |

`threshold_days` and `threshold_day_rate` come together or not at all. The tier rate is not required
to be higher than `hold_day_rate`; a contract may step a hold down, and equal is the same as no tier.

### What is a hold day

A day in `ActorWork::days_held` is a **hold day** when both hold:

1. it is after the actor's first worked day and before their last (between two worked days), and
2. it is inside the contract window, both ends inclusive, an absent end meaning no limit.

A held day that is not one is **ignored**: it costs nothing and does not count towards a threshold.
It is not an error. So a held day before the first worked day, after the last, outside the contract,
or for an actor who works fewer than two days, is simply not a hold day.

### Runs and the threshold

A **run** is the hold days between the same two adjacent worked days, numbered from 1; the numbering
starts again after every worked day. Runs are built from the held days the caller lists, not from
consecutive day indices: day indices include days the production does not shoot (a weekend), and the
rule cannot see which, so a day index that is not listed does not end a run. This is the same unit
as a *gap* in [cost-model.md](cost-model.md#drop-and-pickup-costing).

```
position k of a run:   k <= N  ->  hold_day_rate
                       k >  N  ->  threshold_day_rate          (no threshold: always hold_day_rate)
```

The tier is **marginal**: hold day `N` is the last at the base rate and day `N + 1` the first at the
tier rate. A run of exactly `N` days never reaches the tier. Hold days outside the contract are
dropped before counting, so a run that starts before the contract starts is numbered from its first
day inside it. No amount is computed, only chosen (no multiplication, no rounding); the only
arithmetic is the breakdown's checked total, so an overflow is an `InvalidArgument` when totalled and
never wraps.

One `ACTOR_HOLD` line per hold day, for the single day `[d, d + 1)`, with the actor as the resource,
in day order.

### Worked examples

USD minor units: base `B = 10000` ($100.00), tier `T = 15000` ($150.00), `N = 3` where a threshold
is used. "Works" lists worked days, "held" the listed held days.

| Case | Arithmetic | Pay |
|------|------------|----:|
| one hold day: works 1, 3; held 2 | `1 * 10000` | 10000 |
| two hold days: works 1, 4; held 2, 3 | `2 * 10000` | 20000 |
| exactly at the threshold: held 2, 3, 4 | `3 * 10000` | 30000 |
| one beyond: held 2, 3, 4, 5 | `3 * 10000 + 1 * 15000` | 45000 |
| crosses the threshold: works 1, 7; held 2 to 6 | `3 * 10000 + 2 * 15000 = 30000 + 30000` | 60000 |
| unpaid (`paid` false), held 2 to 5 | no lines | 0 |
| two separate holds, `N = 2`: works 1, 4, 7; held 2, 3, 5, 6 | `(2 * 10000) + (2 * 10000)`: the count restarts | 40000 |
| outside the contract: contract from day 5, works 3, 9; held 4 to 8 | day 4 ignored; days 5, 6, 7 are positions 1 to 3, day 8 is position 4: `3 * 10000 + 1 * 15000` | 45000 |
| a hold across a gap in the list: works 1, 9; held 2, 3, 6, 7 | one run of four: `3 * 10000 + 1 * 15000` | 45000 |
| held before the first worked day: works 5, 6; held 2 | not between two worked days | 0 |

### Config errors

The six codes above, on the field at fault; fields are checked in the order `paid`,
`hold_day_rate`, `threshold_days`, `threshold_day_rate`, then undeclared keys.

| Problem | Code | Field |
|---------|------|-------|
| `paid` or `hold_day_rate` absent | `MissingField` | the field |
| `paid` not a boolean (`"true"`, `1`); a rate or `threshold_days` that is not an integer, or is `null` | `WrongType` | the field |
| `hold_day_rate` or `threshold_day_rate` below 0 (also when `paid` is false) | `NegativeAmount` | the field |
| an integer beyond int64 | `InvalidValue` | the field |
| only one of `threshold_days`, `threshold_day_rate` | `MissingField` | the absent one |
| `threshold_days` below 1 | `InvalidValue` | `threshold_days` |
| any other key | `UnknownField` | the key |

A half-written pair is reported before its value is range-checked, so `threshold_days: 0` with no
rate is `MissingField`. An `ActorWork` with a bad contract window is `InvalidArgument` at pricing,
for every rule.

## Adding a rule

1. Derive from `PaymentRule`, pass the type string to the constructor.
2. `check_config`: usually `check_fields(config, fields)` with the rule's `FieldSpec`s; add
   cross-field checks if needed. Return nothing when valid.
3. `price`: build a `CostBreakdown{config.currency()}`, read fields with `config.amount(...)` and
   friends, add lines. Both methods are `noexcept`.
4. `registry.add(std::make_unique<YourRule>())`.

Nothing else changes. `tests/engine/payment_rule_test.cpp` does exactly this for rules that
exist only in tests, including adding one to a registry that is already in use.

## Choices to know about

1. **`validate` and `cost` are not virtual.** They run the checks every rule needs (envelope,
   currency, valid work, currency of the result) and then call the rule's private `check_config`
   and `price`, as `HardConstraint` does, so a new rule cannot skip them.
2. **The registry is sorted by type.** `types()` is deterministic whatever the order of `add`
   (ADR 0004). A duplicate type is `AlreadyExists`; a null rule or an empty type is
   `InvalidArgument`; the registry is unchanged on error.
3. **Rules read their config on every call.** A `PaymentConfig` keeps the validated JSON and rules
   read fields by name. That is simple and cheap for a handful of fields; if the search ever
   prices millions of actor-days a rule can cache what it needs, and the interface does not have
   to change.
4. **The loader takes a JSON value, not text.** The engine does not read files (ADR 0001) and
   `nlohmann::json` is already its only dependency. Parsing text, and refusing duplicate keys as
   `load_instance_json` does, is the caller's job for now.
5. **Dates are not in `ActorWork`.** A rule sees day indices, since M4-04 the minutes of its
   scenes, and since M4-05 the actor's contract window, but no dates, so a rule that needs weekdays,
   holidays or the production calendar needs `ActorWork` extended. That is a deliberate later
   change, not something a rule can work around.
6. **Building `ActorWork` from a schedule is not part of the rules.** The evaluator
   (`cost_evaluator.hpp`, M4-10, [cost-model.md](cost-model.md#full-schedule-cost-cost_evaluatorhpp))
   fills `scene_times` from the schedule's slots (`Slot::start_minute`, `end_minute`, sorted by
   start) and the scene's actors, `days_held` from the drop-and-pickup costing, and the contract
   window from the actor's `contract_start` and `contract_stop`, then prices the working-day config
   and the `actor_hold` config separately. It knows two rule types by name, `hourly` and
   `hourly_overtime`, as the ones that price overtime themselves, and refuses any other working
   rule that returns an `OVERTIME` line for an actor whose overtime the calendar prices.
