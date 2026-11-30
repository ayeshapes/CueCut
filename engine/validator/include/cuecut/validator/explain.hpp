#pragma once

#include <cstdint>
#include <string>

namespace cuecut::validator::explain {

// The plain-language text of each violation (ticket M4-29, docs/specs/validator.md). These are
// pure string functions: they know nothing of the instance or the schedule, so the wording can be
// read, reviewed and tested on its own.
//
// What a user reads names the scene, the day and the thing in conflict, by external id or by
// name. Days are numbered from 1 ("day 3" is DayIdx 2). There are no tags, indices or slot numbers.
//
// A new hard constraint gets its template here in the same ticket as its check in validator.cpp.
// Constraints without a check are refused by `validate`, so no violation can exist without a
// template; each one has a TODO(M4-29) at the end of explain.cpp.

// A person or place as the user knows it. `name` is its display name, empty when there is none;
// then the text falls back to the external id with its kind ("actor A1").
struct Named {
    std::string id;
    std::string name;
};

// "day 3" for the day index 2.
[[nodiscard]] std::string day_text(std::int32_t day_index);

// "Scene S-104 is on day 3, but Maya Khan is not available that day."
[[nodiscard]] std::string actor_unavailable(const std::string& scene_id, std::int32_t day_index,
                                            const Named& actor);

// "Scene S-210 is on day 1, but Harbour Warehouse is not available that day."
[[nodiscard]] std::string location_unavailable(const std::string& scene_id, std::int32_t day_index,
                                               const Named& location);

// "Scene S-104 is on day 6, but Maya Khan is not under contract that day."
[[nodiscard]] std::string actor_outside_contract(const std::string& scene_id,
                                                 std::int32_t day_index, const Named& actor);

// The scene and its dependency are on the same day, the scene first.
// "Scene SB is shot before scene SA on day 1, but SB needs SA to be shot first."
[[nodiscard]] std::string dependency_later_same_day(const std::string& scene_id,
                                                    const std::string& dependency_id,
                                                    std::int32_t day_index);

// The dependency is on a later day than the scene.
// "Scene SB is on day 1, but it needs scene SA to be shot first, and SA is not shot until day 3."
[[nodiscard]] std::string dependency_on_later_day(const std::string& scene_id,
                                                  std::int32_t scene_day_index,
                                                  const std::string& dependency_id,
                                                  std::int32_t dependency_day_index);

// "Scene SC is not scheduled on any day."
[[nodiscard]] std::string unplaced(const std::string& scene_id);

}  // namespace cuecut::validator::explain
