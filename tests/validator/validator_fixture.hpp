#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/schedule.hpp"

// One small problem and its constraint set, shared by the validator tests. Every expected answer
// in those tests is worked out from the facts below.
//
// Three days (0, 1, 2). Day ranges in the JSON end exclusive.
//   location L1: available every day.       location L2: available days 0 and 2, not 1.
//   actor A1: available days 0 and 2.       no contract limit.
//   actor A2: available every day.          contract stops after day 1 (inclusive): days 0, 1.
//   actor A3: available days 0 and 2.       contract starts on day 2 (inclusive): day 2 only.
//   scene SA (0): L1, A1.            scene SB (1): L2, A1 + A2, after SA.
//   scene SC (2): L1, A2.            scene SD (3): L1, A1 + A3.
//   scene SE (4): L2, A2.
// Hard constraints, in this order: AV-ACTOR, AV-LOC, CONTRACT, DEPS.
namespace cuecut::testing::validator {

inline constexpr cuecut::engine::SceneIdx kSA{0};
inline constexpr cuecut::engine::SceneIdx kSB{1};
inline constexpr cuecut::engine::SceneIdx kSC{2};
inline constexpr cuecut::engine::SceneIdx kSD{3};
inline constexpr cuecut::engine::SceneIdx kSE{4};

cuecut::engine::ProblemInstance make_problem();

// AV-ACTOR, AV-LOC, CONTRACT and DEPS (all hard), in that order.
cuecut::engine::ConstraintSet make_constraints();

// A ConstraintSpec for tests that need other types or strengths.
cuecut::engine::ConstraintSpec make_spec(cuecut::engine::ConstraintType type,
                                         const std::string& tag, cuecut::engine::Strength strength,
                                         cuecut::engine::ConstraintParams params,
                                         std::int32_t weight = 0);

struct Placed {
    cuecut::engine::SceneIdx scene;
    std::int32_t day = 0;
};

// An empty schedule for the problem, then the scenes added day by day, each at the end of its
// day, in the order given. Every slot is 09:00 to 10:00.
cuecut::engine::Schedule make_schedule(const cuecut::engine::ProblemInstance& problem,
                                       const std::vector<Placed>& placed);

// The known-good schedule: day 0 [SA, SB, SE], day 1 [SC], day 2 [SD].
cuecut::engine::Schedule known_good(const cuecut::engine::ProblemInstance& problem);

}  // namespace cuecut::testing::validator
