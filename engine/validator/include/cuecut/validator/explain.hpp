#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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

// The scene is the one at which the day's work first goes past what the calendar allows. The
// minutes are the whole day's work and the most the day allows (regular day plus overtime).
// "Scene SE is on day 1, and with it the day's work takes 360 minutes, but at most 330 minutes are
// allowed."
[[nodiscard]] std::string day_too_long(const std::string& scene_id, std::int32_t day_index,
                                       std::int64_t needed_minutes, std::int64_t allowed_minutes);

// The scene holds the actor's call on this day; the rest is counted from their wrap on the earlier
// working day to this call.
// "Scene SD is on day 2, but actor A1 wraps on day 1 and has only 600 minutes of rest before this
// call, and at least 660 minutes are required."
[[nodiscard]] std::string turnaround_too_short(const std::string& scene_id, std::int32_t day_index,
                                               const Named& actor, std::int32_t wrap_day_index,
                                               std::int64_t rest_minutes,
                                               std::int64_t required_minutes);

// The scene's day is one the company does not work at all.
// "Scene SE is on day 5, but the company does not work that day."
[[nodiscard]] std::string day_not_worked(const std::string& scene_id, std::int32_t day_index);

// The scene's slot is outside the hours its daylight rule allows that day. `from` and `to` are the
// rule's limits as minutes of the day (sunrise plus the first offset, sunset minus the second).
// `location` is empty for the scene's own rule and names the location for a location's rule. When
// `from` is not before `to` the rule leaves no time at all.
// "Scene SD is on day 1 from 06:10 to 07:10, but its daylight rule allows it only from 06:30 to
// 19:00."
// "Scene SD is on day 3 from 18:45 to 19:46, but the daylight rule of location L2 allows it only
// from 06:15 to 19:45."
[[nodiscard]] std::string outside_daylight(const std::string& scene_id, std::int32_t day_index,
                                           std::int32_t start_minute, std::int32_t end_minute,
                                           std::int32_t from_minute, std::int32_t to_minute,
                                           const std::optional<Named>& location);

// The scene has a daylight rule, but the calendar has no sunrise and sunset for its day.
// "Scene SD is on day 3 and has a daylight rule, but the calendar has no sunrise and sunset for
// that day."
[[nodiscard]] std::string no_daylight_data(const std::string& scene_id, std::int32_t day_index);

// The location's permit does not cover the scene's day at all.
// "Scene SD is on day 3, but the permit for Harbour Warehouse does not allow shooting that day."
[[nodiscard]] std::string day_not_permitted(const std::string& scene_id, std::int32_t day_index,
                                            const Named& location);

// The day is permitted but the slot does not fit inside one permitted time window. `windows` are
// the location's permitted hours as (from, to) minutes of the day, in order, adjacent ones joined.
// "Scene SD is on day 1 from 06:10 to 07:10, but the permit for location L2 allows shooting only
// from 08:00 to 12:00 and from 13:00 to 17:00."
[[nodiscard]] std::string outside_permit_hours(
    const std::string& scene_id, std::int32_t day_index, std::int32_t start_minute,
    std::int32_t end_minute, const Named& location,
    const std::vector<std::pair<std::int32_t, std::int32_t>>& windows);

}  // namespace cuecut::validator::explain
