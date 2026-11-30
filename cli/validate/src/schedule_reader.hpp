#pragma once

#include <string>

#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"

namespace cuecut::cli {

// Reads a schedule file's text into an engine Schedule for `problem`. Format:
//
//   { "days": [ [ { "scene": "S1", "start": 540, "end": 600 }, ... ], [], ... ] }
//
// "days" has one array per day of the instance (day index = position); a day's slots are in
// running order; "scene" is the scene's external id; "start" and "end" are whole minutes. Other
// keys are ignored. Anything else is InvalidArgument with a message naming what is wrong. It
// checks the shape of the file and places what it says; whether the schedule is any good is the
// validator's business.
[[nodiscard]] engine::Result<engine::Schedule> read_schedule(const engine::ProblemInstance& problem,
                                                             const std::string& text);

}  // namespace cuecut::cli
