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
// Calendar: day 0 is a Monday; Monday to Wednesday work 09:00-13:00 (540..780, 240 minutes), no
// meal, no overtime, no buffers. Every scene lasts 60 minutes, so a day holds at most 4 scenes (240
// minutes, exactly the limit) and a fifth breaks DLIMIT.
// Minimum turnaround 1380. Every slot is 09:00-10:00 (540..600), so an actor on two consecutive
// days has 1 x 1440 + 540 - 600 = 1380 minutes of rest: exactly the minimum, legal everywhere.
// Hard constraints, in this order: AV-ACTOR, AV-LOC, CONTRACT, DEPS, DLIMIT, TURN, DAYLIGHT,
// PERMIT. This problem has no daylight rule and no permit, so DAYLIGHT and PERMIT hold for every
// schedule of it; make_daylight_problem below is the one that exercises it.
namespace cuecut::testing::validator {

inline constexpr cuecut::engine::SceneIdx kSA{0};
inline constexpr cuecut::engine::SceneIdx kSB{1};
inline constexpr cuecut::engine::SceneIdx kSC{2};
inline constexpr cuecut::engine::SceneIdx kSD{3};
inline constexpr cuecut::engine::SceneIdx kSE{4};

cuecut::engine::ProblemInstance make_problem();

// AV-ACTOR, AV-LOC, CONTRACT, DEPS, DLIMIT, TURN, DAYLIGHT and PERMIT (all hard), in that order.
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

// ---- Daylight -----------------------------------------------------------------------------------
// Three days. The calendar's sunrise and sunset in minutes of the day:
//   days 0 and 1   sunrise 360 (06:00)  sunset 1200 (20:00)
//   day 2          no data
// A rule {after, before} allows a slot [start, end) when start >= sunrise + after and
// end <= sunset - before (both ends inclusive). Location L1 has no rule; location L2 has {15, 15}.
// Every scene lasts 60 minutes and has the one actor A1, who is available every day.
//   P at L1, rule {30, 60}    days 0, 1: start >= 390, end <= 1140
//   Q at L2, no scene rule    days 0, 1: (location rule) start >= 375, end <= 1185
//   R at L2, rule {0, 0}      days 0, 1: own rule start >= 360, end <= 1200 AND the location rule
//   N at L1, no rule          always fine
//   Z at L1, rule {600, 600}  days 0, 1: start >= 960 and end <= 600: no slot can satisfy it
// Only DAYLIGHT is checked: the constraint set is that one spec, tag "DAYLIGHT".
inline constexpr cuecut::engine::SceneIdx kDayP{0};
inline constexpr cuecut::engine::SceneIdx kDayQ{1};
inline constexpr cuecut::engine::SceneIdx kDayR{2};
inline constexpr cuecut::engine::SceneIdx kDayN{3};
inline constexpr cuecut::engine::SceneIdx kDayZ{4};

cuecut::engine::ProblemInstance make_daylight_problem();

// The set holding only the hard DAYLIGHT constraint.
cuecut::engine::ConstraintSet make_daylight_constraints();

// ---- Permit -------------------------------------------------------------------------------------
// Three days (0, 1, 2). Every location is available every day; only the permits differ. Every
// scene lasts 60 minutes and has the one actor A1. A slot [start, end) is legal when its day is a
// permitted date (or the location has none) and it lies inside ONE permitted window (or the
// location has none); windows that touch are one window.
//   PA at L1  no permit                           any day, any time
//   PB at L2  dates {0, 2}; windows [480, 720), [720, 1020) (together 480..1020) and [1080, 1200)
//   PC at L3  no dates; window [600, 900)         any day, start >= 600 and end <= 900
// Minutes as clock times: 480 = 08:00, 600 = 10:00, 900 = 15:00, 1020 = 17:00, 1080 = 18:00,
// 1200 = 20:00. DayIdx 0 is "day 1".
inline constexpr cuecut::engine::SceneIdx kPermA{0};
inline constexpr cuecut::engine::SceneIdx kPermB{1};
inline constexpr cuecut::engine::SceneIdx kPermC{2};

cuecut::engine::ProblemInstance make_permit_problem();

// The set holding only the hard PERMIT constraint.
cuecut::engine::ConstraintSet make_permit_constraints();

struct PlacedAt {
    cuecut::engine::SceneIdx scene;
    std::int32_t day = 0;
    std::int32_t start = 0;
    std::int32_t end = 0;
};

// The scenes added day by day, each at the end of its day, in the order given, with the times
// given.
cuecut::engine::Schedule make_timed_schedule(const cuecut::engine::ProblemInstance& problem,
                                             const std::vector<PlacedAt>& placed);

}  // namespace cuecut::testing::validator
