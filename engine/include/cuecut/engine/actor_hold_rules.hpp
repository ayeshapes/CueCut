#pragma once

#include <string_view>

#include "cuecut/engine/payment_rule_registry.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// The actor hold-day payment rule (docs/specs/payment-rules.md, "Hold pay"). It is a
// `PaymentRule` registered through the registry (M4-03), and it prices the days an actor is held
// only: the working-day rules (actor_payment_rules.hpp) price the worked days and skip held ones,
// so an actor's pay is the sum of the two breakdowns and nothing is paid twice.
//
//   actor_hold   { paid, hold_day_rate, [threshold_days, threshold_day_rate] }
//
// `paid` says whether holds are paid at all; an unpaid hold costs nothing and has no lines.
// `hold_day_rate` is the amount for one hold day, in minor units (required even when unpaid, so
// that turning `paid` on needs no other edit). `threshold_days` (an integer of at least 1) and
// `threshold_day_rate` (an amount) come together or not at all: hold days 1 to `threshold_days` of
// a run pay `hold_day_rate`, and hold day `threshold_days` + 1 onwards pay `threshold_day_rate`.
//
// A hold day is a day in `ActorWork::days_held` that
//   - lies after the actor's first worked day and before their last (between two worked days), and
//   - lies inside the actor's contract window (`contract_start` and `contract_stop`, inclusive).
// A held day that is not one is ignored: it costs nothing and is not counted towards a threshold.
//
// A run is the hold days between the same two adjacent worked days, numbered from 1. The count
// starts again after every worked day. Runs are made of the held days the caller lists, not of
// consecutive day indices, so a day index that is not listed (a weekend) does not end a run.
//
// One ACTOR_HOLD line per hold day, for the single day [d, d + 1), with the actor as the resource.
inline constexpr std::string_view kActorHoldType = "actor_hold";

// Adds the rule to `registry`: AlreadyExists, with the registry unchanged, when the type is taken.
[[nodiscard]] Status register_actor_hold_rules(PaymentRuleRegistry& registry) noexcept;

}  // namespace cuecut::engine
