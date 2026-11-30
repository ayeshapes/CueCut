#pragma once

#include <string_view>

#include "cuecut/engine/payment_rule_registry.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// The actor working-day payment rules (docs/specs/payment-rules.md, "Rules that ship"). Each is
// a `PaymentRule` registered through the registry (M4-03); this header is the only place that
// names them, and nothing that loads or prices a config does.
//
//   flat_daily       { day_rate }
//   hourly           { hourly_rate, min_call_hours }
//   hourly_overtime  { hourly_rate, min_call_hours, overtime_threshold_hours,
//                      overtime_multiplier_percent }
//
// Amounts are integer minor units, hours are whole hours, the multiplier is an integer
// percentage (150 is time and a half). Hours worked in a day are taken from the scene times of
// `ActorWork`: from the start of the day's first scene to the end of its last.
inline constexpr std::string_view kFlatDailyType = "flat_daily";
inline constexpr std::string_view kHourlyType = "hourly";
inline constexpr std::string_view kHourlyOvertimeType = "hourly_overtime";

// Adds the three rules to `registry`. All or nothing: AlreadyExists, with the registry
// unchanged, when any of the three types is already taken.
[[nodiscard]] Status register_actor_payment_rules(PaymentRuleRegistry& registry) noexcept;

}  // namespace cuecut::engine
