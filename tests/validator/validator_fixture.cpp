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
  "production_calendar": {
    "day_zero_weekday": "MONDAY",
    "weekly_hours": [
      { "weekday": "MONDAY", "start_minute": 540, "end_minute": 780 },
      { "weekday": "TUESDAY", "start_minute": 540, "end_minute": 780 },
      { "weekday": "WEDNESDAY", "start_minute": 540, "end_minute": 780 }
    ],
    "min_turnaround_minutes": 1380
  },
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

constexpr const char* kDaylightProblemJson = R"({
  "day_count": 3,
  "production_calendar": {
    "day_zero_weekday": "MONDAY",
    "daylight_periods": [ { "start_day": 0, "end_day": 2, "sunrise_minute": 360, "sunset_minute": 1200 } ]
  },
  "locations": [
    { "id": "L1", "availability": [ { "start_day": 0, "end_day": 3 } ] },
    { "id": "L2", "availability": [ { "start_day": 0, "end_day": 3 } ],
      "daylight": { "minutes_after_sunrise": 15, "minutes_before_sunset": 15 } }
  ],
  "actors": [ { "id": "A1", "availability": [ { "start_day": 0, "end_day": 3 } ] } ],
  "scenes": [
    { "id": "P", "location_id": "L1", "actor_ids": ["A1"], "page_eighths": 8,
      "interior_exterior": "EXTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1,
      "daylight": { "minutes_after_sunrise": 30, "minutes_before_sunset": 60 } },
    { "id": "Q", "location_id": "L2", "actor_ids": ["A1"], "page_eighths": 8,
      "interior_exterior": "EXTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "R", "location_id": "L2", "actor_ids": ["A1"], "page_eighths": 8,
      "interior_exterior": "EXTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1,
      "daylight": {} },
    { "id": "N", "location_id": "L1", "actor_ids": ["A1"], "page_eighths": 8,
      "interior_exterior": "EXTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "Z", "location_id": "L1", "actor_ids": ["A1"], "page_eighths": 8,
      "interior_exterior": "EXTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1,
      "daylight": { "minutes_after_sunrise": 600, "minutes_before_sunset": 600 } }
  ]
})";

constexpr const char* kPermitProblemJson = R"({
  "day_count": 3,
  "production_calendar": { "day_zero_weekday": "MONDAY" },
  "locations": [
    { "id": "L1", "availability": [ { "start_day": 0, "end_day": 3 } ] },
    { "id": "L2", "availability": [ { "start_day": 0, "end_day": 3 } ],
      "permit": {
        "permitted_dates": [ { "start_day": 0, "end_day": 1 }, { "start_day": 2, "end_day": 3 } ],
        "time_windows": [ { "start_minute": 480, "end_minute": 720 },
                          { "start_minute": 720, "end_minute": 1020 },
                          { "start_minute": 1080, "end_minute": 1200 } ] } },
    { "id": "L3", "availability": [ { "start_day": 0, "end_day": 3 } ],
      "permit": { "time_windows": [ { "start_minute": 600, "end_minute": 900 } ] } }
  ],
  "actors": [ { "id": "A1", "availability": [ { "start_day": 0, "end_day": 3 } ] } ],
  "scenes": [
    { "id": "PA", "location_id": "L1", "actor_ids": ["A1"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "PB", "location_id": "L2", "actor_ids": ["A1"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "PC", "location_id": "L3", "actor_ids": ["A1"], "page_eighths": 8,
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
    const Status e = set.add(make_spec(ConstraintType::DailyHourLimit, "DLIMIT", Strength::Hard,
                                       cuecut::engine::DailyHourLimitParams{1440, 0}));
    const Status f = set.add(make_spec(ConstraintType::Turnaround, "TURN", Strength::Hard,
                                       cuecut::engine::TurnaroundParams{1}));
    const Status g =
        set.add(make_spec(ConstraintType::DaylightWindow, "DAYLIGHT", Strength::Hard, NoParams{}));
    const Status h = set.add(
        make_spec(ConstraintType::PermitRestrictions, "PERMIT", Strength::Hard, NoParams{}));
    EXPECT_TRUE(a.ok() && b.ok() && c.ok() && d.ok() && e.ok() && f.ok() && g.ok() && h.ok());
    return set;
}

ProblemInstance make_daylight_problem() {
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(kDaylightProblemJson);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

ConstraintSet make_daylight_constraints() {
    ConstraintSet set;
    const Status added = set.add(make_spec(ConstraintType::DaylightWindow, "DAYLIGHT",
                                           Strength::Hard, cuecut::engine::NoParams{}));
    EXPECT_TRUE(added.ok()) << added.to_string();
    return set;
}

ProblemInstance make_permit_problem() {
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(kPermitProblemJson);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

ConstraintSet make_permit_constraints() {
    ConstraintSet set;
    const Status added = set.add(make_spec(ConstraintType::PermitRestrictions, "PERMIT",
                                           Strength::Hard, cuecut::engine::NoParams{}));
    EXPECT_TRUE(added.ok()) << added.to_string();
    return set;
}

Schedule make_timed_schedule(const ProblemInstance& problem, const std::vector<PlacedAt>& placed) {
    Result<Schedule> created = Schedule::create(problem.day_count(), problem.scene_count());
    EXPECT_TRUE(created.ok()) << created.status().to_string();
    Schedule schedule = std::move(created).value();
    for (const PlacedAt& p : placed) {
        const auto position = static_cast<std::int32_t>(schedule.slots_of(DayIdx{p.day}).size());
        const Status added =
            schedule.add_scene(DayIdx{p.day}, position, Slot{p.scene, p.start, p.end, false});
        EXPECT_TRUE(added.ok()) << added.to_string();
    }
    return schedule;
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
