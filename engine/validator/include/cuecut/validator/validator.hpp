#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"

namespace cuecut::validator {

// The independent validator (docs/specs/validator.md). It judges a finished schedule from the
// instance, the hard constraints and the schedule alone. It shares no code with the search: it
// does not use the hard-constraint evaluators, and a CI check keeps search headers out of this
// target.

// Tag of the built-in completeness check: a scene of the instance that the schedule does not
// place. Every constraint tag starting with kReservedTagPrefix is reserved for built-in checks,
// so a violation's tag is never ambiguous; `validate` refuses a constraint set that uses one.
inline constexpr std::string_view kUnplacedTag = "cuecut:unplaced";
inline constexpr std::string_view kReservedTagPrefix = "cuecut:";

// One breach of one hard constraint.
struct Violation {
    std::string tag;       // the constraint's tag, or kUnplacedTag
    std::string scene_id;  // the scene's external id
    std::string explain;   // plain language: what is wrong, naming scene, day and actor/location

    friend bool operator==(const Violation&, const Violation&) noexcept = default;
};

// Every violation of the instance's hard constraints by `schedule`; empty when the schedule is
// valid. Soft constraints are not checked.
//
// A scene breaks a constraint once per cause: one violation for each unavailable actor, each
// actor outside the contract, each dependency that is not before the scene.
//
// Order is fixed: unplaced scenes first (scene order), then each hard constraint in the set's
// order. Within one constraint: day by day and slot by slot for availability and contract, scene
// by scene for dependencies.
//
// Checked: Availability of kind Actor and Location, ContractWindow, Dependencies, and that every
// scene is placed. Errors (never a skipped constraint):
//   InvalidArgument  the schedule has other day or scene counts than the instance; a hard
//                    constraint has no check here yet (every other hard type, and Availability
//                    of kind Crew or Equipment), the context names its tag; a tag is reserved.
[[nodiscard]] engine::Result<std::vector<Violation>> validate(
    const engine::ProblemInstance& problem, const engine::ConstraintSet& constraints,
    const engine::Schedule& schedule) noexcept;

}  // namespace cuecut::validator
