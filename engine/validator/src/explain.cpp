#include "cuecut/validator/explain.hpp"

#include <string>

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

// Templates for the hard constraints that have no check yet. `validate` refuses each of them, so
// no violation can exist without a template; the template and its golden test arrive in the same
// ticket as the check (docs/specs/validator.md).
// TODO(M4-29): FixedDateAndLocks: the scene is not on its fixed day, or its locked placement moved.
// TODO(M4-29): DailyHourLimit: the day's work is longer than the allowed hours.
// TODO(M4-29): Turnaround: the rest between two days is shorter than the minimum.
// TODO(M4-29): DaylightWindow: a daylight scene is outside the hours of daylight.
// TODO(M4-29): PermitRestrictions: the location's permit does not allow the scene on that day.
// TODO(M4-29): EquipmentCapacity: more equipment is needed at once than there is.

}  // namespace cuecut::validator::explain
