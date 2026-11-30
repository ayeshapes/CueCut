#include "validator_fixture.hpp"

#include <gtest/gtest.h>

#include <utility>

#include "cuecut/engine/instance_json.hpp"

namespace cuecut::testing::validator {

namespace {

using cuecut::engine::ConstraintParams;
using cuecut::engine::ConstraintSet;
using cuecut::engine::ConstraintSpec;
using cuecut::engine::ConstraintType;
using cuecut::engine::DayIdx;
using cuecut::engine::ProblemInstance;
using cuecut::engine::Result;
using cuecut::engine::Schedule;
using cuecut::engine::Slot;
using cuecut::engine::Status;
using cuecut::engine::Strength;

constexpr const char* kProblemJson = R"({
  "day_count": 3,
  "production_calendar": { "day_zero_weekday": "MONDAY" },
  "locations": [
    { "id": "L1", "availability": [ { "start_day": 0, "end_day": 3 } ] },
    { "id": "L2", "availability": [ { "start_day": 0, "end_day": 1 }, { "start_day": 2, "end_day": 3 } ] }
  ],
  "actors": [
    { "id": "A1", "availability": [ { "start_day": 0, "end_day": 1 }, { "start_day": 2, "end_day": 3 } ] },
    { "id": "A2", "availability": [ { "start_day": 0, "end_day": 3 } ], "contract_stop_day": 1 },
    { "id": "A3", "availability": [ { "start_day": 0, "end_day": 1 }, { "start_day": 2, "end_day": 3 } ], "contract_start_day": 2 }
  ],
  "scenes": [
    { "id": "SA", "location_id": "L1", "actor_ids": ["A1"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "SB", "location_id": "L2", "actor_ids": ["A1", "A2"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1,
      "dependencies": ["SA"] },
    { "id": "SC", "location_id": "L1", "actor_ids": ["A2"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "SD", "location_id": "L1", "actor_ids": ["A1", "A3"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "SE", "location_id": "L2", "actor_ids": ["A2"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 }
  ]
})";

}  // namespace

ProblemInstance make_problem() {
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(kProblemJson);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

ConstraintSpec make_spec(ConstraintType type, const std::string& tag, Strength strength,
                         ConstraintParams params, std::int32_t weight) {
    ConstraintSpec::Spec s;
    s.type = type;
    s.strength = strength;
    s.params = std::move(params);
    s.weight = weight;
    s.tag = tag;
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(s));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

ConstraintSet make_constraints() {
    using cuecut::engine::AvailabilityParams;
    using cuecut::engine::NoParams;
    using cuecut::engine::ResourceKind;
    ConstraintSet set;
    const Status a = set.add(make_spec(ConstraintType::Availability, "AV-ACTOR", Strength::Hard,
                                       AvailabilityParams{ResourceKind::Actor}));
    const Status b = set.add(make_spec(ConstraintType::Availability, "AV-LOC", Strength::Hard,
                                       AvailabilityParams{ResourceKind::Location}));
    const Status c =
        set.add(make_spec(ConstraintType::ContractWindow, "CONTRACT", Strength::Hard, NoParams{}));
    const Status d =
        set.add(make_spec(ConstraintType::Dependencies, "DEPS", Strength::Hard, NoParams{}));
    EXPECT_TRUE(a.ok() && b.ok() && c.ok() && d.ok());
    return set;
}

Schedule make_schedule(const ProblemInstance& problem, const std::vector<Placed>& placed) {
    Result<Schedule> created = Schedule::create(problem.day_count(), problem.scene_count());
    EXPECT_TRUE(created.ok()) << created.status().to_string();
    Schedule schedule = std::move(created).value();
    for (const Placed& p : placed) {
        const auto position = static_cast<std::int32_t>(schedule.slots_of(DayIdx{p.day}).size());
        const Status added =
            schedule.add_scene(DayIdx{p.day}, position, Slot{p.scene, 540, 600, false});
        EXPECT_TRUE(added.ok()) << added.to_string();
    }
    return schedule;
}

Schedule known_good(const ProblemInstance& problem) {
    return make_schedule(problem, {{kSA, 0}, {kSB, 0}, {kSE, 0}, {kSC, 1}, {kSD, 2}});
}

}  // namespace cuecut::testing::validator
