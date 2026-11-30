#pragma once

#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::cli {

// The hard constraints `cuecut validate` judges a schedule by: every one the validator has a check
// for, in the validator's order: actor availability, location availability, contract window,
// dependencies. Tags (they appear in JSON output): "actor-availability", "location-availability",
// "contract-window", "dependencies".
[[nodiscard]] engine::Result<engine::ConstraintSet> standard_constraints();

}  // namespace cuecut::cli
