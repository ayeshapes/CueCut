#include "cuecut/validator/explain.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cuecut::validator::explain {

namespace {

std::string person(const Named& actor) {
    return actor.name.empty() ? "actor " + actor.id : actor.name;
}

std::string place(const Named& location) {
    return location.name.empty() ? "location " + location.id : location.name;
}

// "Scene S-104 is on day 3"
std::string scene_on_day(const std::string& scene_id, std::int32_t day_index) {
    return "Scene " + scene_id + " is on " + day_text(day_index);
}

// "06:30"; the end of the day, 1440, is "24:00".
std::string clock(std::int32_t minute) {
    const std::int32_t h = minute / 60;
    const std::int32_t m = minute % 60;
    return (h < 10 ? "0" : "") + std::to_string(h) + (m < 10 ? ":0" : ":") + std::to_string(m);
}

// "Scene S is on day 3 from 06:10 to 07:10"
std::string scene_on_day_at(const std::string& scene_id, std::int32_t day_index,
                            std::int32_t start_minute, std::int32_t end_minute) {
    return scene_on_day(scene_id, day_index) + " from " + clock(start_minute) + " to " +
           clock(end_minute);
}

}  // namespace

std::string day_text(std::int32_t day_index) { return "day " + std::to_string(day_index + 1); }

std::string actor_unavailable(const std::string& scene_id, std::int32_t day_index,
                              const Named& actor) {
    return scene_on_day(scene_id, day_index) + ", but " + person(actor) +
           " is not available that day.";
}

std::string location_unavailable(const std::string& scene_id, std::int32_t day_index,
                                 const Named& location) {
    return scene_on_day(scene_id, day_index) + ", but " + place(location) +
           " is not available that day.";
}

std::string actor_outside_contract(const std::string& scene_id, std::int32_t day_index,
                                   const Named& actor) {
    return scene_on_day(scene_id, day_index) + ", but " + person(actor) +
           " is not under contract that day.";
}

std::string dependency_later_same_day(const std::string& scene_id, const std::string& dependency_id,
                                      std::int32_t day_index) {
    return "Scene " + scene_id + " is shot before scene " + dependency_id + " on " +
           day_text(day_index) + ", but " + scene_id + " needs " + dependency_id +
           " to be shot first.";
}

std::string dependency_on_later_day(const std::string& scene_id, std::int32_t scene_day_index,
                                    const std::string& dependency_id,
                                    std::int32_t dependency_day_index) {
    return scene_on_day(scene_id, scene_day_index) + ", but it needs scene " + dependency_id +
           " to be shot first, and " + dependency_id + " is not shot until " +
           day_text(dependency_day_index) + ".";
}

std::string unplaced(const std::string& scene_id) {
    return "Scene " + scene_id + " is not scheduled on any day.";
}

std::string day_too_long(const std::string& scene_id, std::int32_t day_index,
                         std::int64_t needed_minutes, std::int64_t allowed_minutes) {
    return scene_on_day(scene_id, day_index) + ", and with it the day's work takes " +
           std::to_string(needed_minutes) + " minutes, but at most " +
           std::to_string(allowed_minutes) + " minutes are allowed.";
}

std::string turnaround_too_short(const std::string& scene_id, std::int32_t day_index,
                                 const Named& actor, std::int32_t wrap_day_index,
                                 std::int64_t rest_minutes, std::int64_t required_minutes) {
    return scene_on_day(scene_id, day_index) + ", but " + person(actor) + " wraps on " +
           day_text(wrap_day_index) + " and has only " + std::to_string(rest_minutes) +
           " minutes of rest before this call, and at least " + std::to_string(required_minutes) +
           " minutes are required.";
}

std::string day_not_worked(const std::string& scene_id, std::int32_t day_index) {
    return scene_on_day(scene_id, day_index) + ", but the company does not work that day.";
}

std::string outside_daylight(const std::string& scene_id, std::int32_t day_index,
                             std::int32_t start_minute, std::int32_t end_minute,
                             std::int32_t from_minute, std::int32_t to_minute,
                             const std::optional<Named>& location) {
    const std::string whose = location.has_value() ? "the daylight rule of " + place(*location)
                                                   : std::string("its daylight rule");
    const std::string head =
        scene_on_day_at(scene_id, day_index, start_minute, end_minute) + ", but " + whose;
    if (from_minute >= to_minute) {
        return head + " leaves no time that day.";
    }
    return head + " allows it only from " + clock(from_minute) + " to " + clock(to_minute) + ".";
}

std::string no_daylight_data(const std::string& scene_id, std::int32_t day_index) {
    return scene_on_day(scene_id, day_index) +
           " and has a daylight rule, but the calendar has no sunrise and sunset for that day.";
}

std::string day_not_permitted(const std::string& scene_id, std::int32_t day_index,
                              const Named& location) {
    return scene_on_day(scene_id, day_index) + ", but the permit for " + place(location) +
           " does not allow shooting that day.";
}

std::string outside_permit_hours(
    const std::string& scene_id, std::int32_t day_index, std::int32_t start_minute,
    std::int32_t end_minute, const Named& location,
    const std::vector<std::pair<std::int32_t, std::int32_t>>& windows) {
    std::string allowed;
    for (const auto& [from, to] : windows) {
        allowed += (allowed.empty() ? "" : " and ") + std::string("from ") + clock(from) + " to " +
                   clock(to);
    }
    return scene_on_day_at(scene_id, day_index, start_minute, end_minute) +
           ", but the permit for " + place(location) + " allows shooting only " + allowed + ".";
}

// Templates for the hard constraints that have no check yet. `validate` refuses each of them, so
// no violation can exist without a template; the template and its golden test arrive in the same
// ticket as the check (docs/specs/validator.md).
// TODO(M4-29): FixedDateAndLocks: the scene is not on its fixed day, or its locked placement moved.
// TODO(M4-29): EquipmentCapacity: more equipment is needed at once than there is.

}  // namespace cuecut::validator::explain
