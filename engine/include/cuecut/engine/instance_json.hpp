#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// The JSON form of a ProblemInstance (schema v0 draft, docs/specs/instance-json.md).
// Text in, text out: reading and writing files is the caller's job (ADR 0001).

// Longest horizon the format carries (about 100 years). A domain costs memory per
// day, so the day count read from untrusted text must be bounded.
inline constexpr std::int32_t kMaxInstanceDayCount = 36600;

// Builds an instance from JSON text. Loading is strict: nothing in the input is
// dropped, guessed or coerced, except the documented API-only fields.
//
//   InvalidArgument  not JSON; a duplicate key; an unknown or missing field; a
//                    wrong type; a value out of range
//   NotFound         a location, actor or scene id that does not exist
//   AlreadyExists    two scenes, actors or locations with the same id
//
// and whatever Actor, Location, ProductionCalendar and ProblemInstance report
// (including Infeasible). The context names the field, as in
// "instance JSON: scenes[2].location_id: 'L-9'"; errors found by
// ProblemInstance::create keep its own context.
[[nodiscard]] Result<ProblemInstance> load_instance_json(std::string_view text) noexcept;

// The canonical JSON text of an instance: keys sorted, two-space indent, optional
// fields left out when they hold their default. Loading it gives an equal instance.
//
// For an instance that could not be loaded back: InvalidArgument when day_count
// exceeds kMaxInstanceDayCount or a string is not valid UTF-8, AlreadyExists when
// two scenes, actors or locations share an id.
[[nodiscard]] Result<std::string> dump_instance_json(const ProblemInstance& instance) noexcept;

}  // namespace cuecut::engine
