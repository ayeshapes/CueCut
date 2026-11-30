// The validator and the hard-constraint evaluators are two separate implementations of the same
// rules (the validator must share no code with the search). This test is where they meet: it
// uses the evaluators as an oracle over every complete schedule of a small problem. The
// production validator never includes the evaluators; only this test does.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/hard_constraint.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/validator/validator.hpp"
#include "validator_fixture.hpp"

using cuecut::engine::ConstraintSet;
using cuecut::engine::DayIdx;
using cuecut::engine::HardConstraintRegistry;
using cuecut::engine::ProblemInstance;
using cuecut::engine::Result;
using cuecut::engine::SceneIdx;
using cuecut::engine::Schedule;
using cuecut::engine::Slot;
using cuecut::validator::Violation;
using namespace cuecut::testing::validator;

namespace {

struct Counters {
    std::size_t schedules = 0;
    std::size_t with_violations = 0;
};

// Places scenes `scene`.. in turn, each at every day and every position, and at the end compares
// the validator with the evaluators for that complete schedule.
void enumerate(const ProblemInstance& problem, const ConstraintSet& constraints,
               const HardConstraintRegistry& oracle, const Schedule& schedule, std::int32_t scene,
               Counters& counters) {
    if (scene == problem.scene_count()) {
        ++counters.schedules;
        Result<std::vector<Violation>> found =
            cuecut::validator::validate(problem, constraints, schedule);
        ASSERT_TRUE(found.ok()) << found.status().to_string();

        std::set<std::string> from_validator;
        for (const Violation& v : found.value()) {
            from_validator.insert(v.tag);
        }
        std::set<std::string> from_oracle;
        for (const auto& evaluator : oracle.constraints()) {
            if (!evaluator->is_satisfied(problem, schedule)) {
                from_oracle.insert(evaluator->tag());
            }
        }
        EXPECT_EQ(from_validator, from_oracle) << "schedule hash " << schedule.hash();
        EXPECT_EQ(found.value().empty(), oracle.is_satisfied(problem, schedule));
        counters.with_violations += found.value().empty() ? 0U : 1U;
        return;
    }
    for (std::int32_t day = 0; day < problem.day_count(); ++day) {
        const auto slots = static_cast<std::int32_t>(schedule.slots_of(DayIdx{day}).size());
        for (std::int32_t position = 0; position <= slots; ++position) {
            Schedule next = schedule;
            ASSERT_TRUE(
                next.add_scene(DayIdx{day}, position, Slot{SceneIdx{scene}, 540, 600, false}).ok());
            enumerate(problem, constraints, oracle, next, scene + 1, counters);
        }
    }
}

}  // namespace

TEST(ValidatorAgreement, MatchesTheEvaluatorsOnEveryCompleteSchedule) {
    const ProblemInstance problem = make_problem();
    const ConstraintSet constraints = make_constraints();
    Result<HardConstraintRegistry> oracle = HardConstraintRegistry::from_constraints(constraints);
    ASSERT_TRUE(oracle.ok()) << oracle.status().to_string();

    Counters counters;
    enumerate(problem, constraints, oracle.value(), make_schedule(problem, {}), 0, counters);

    // 3 * 4 * 5 * 6 * 7 ways to insert five scenes into three days.
    EXPECT_EQ(counters.schedules, 2520U);
    // Neither everything nor nothing is good, so the comparison is not trivial.
    EXPECT_GT(counters.with_violations, 0U);
    EXPECT_LT(counters.with_violations, counters.schedules);
}
