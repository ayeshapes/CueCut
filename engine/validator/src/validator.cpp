#include "cuecut/validator/validator.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/actor.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/location.hpp"
#include "cuecut/engine/production_calendar.hpp"
#include "cuecut/engine/scene.hpp"
#include "cuecut/engine/status.hpp"
#include "cuecut/validator/explain.hpp"

namespace cuecut::validator {

namespace {

using engine::ActorIdx;
using engine::ConstraintSpec;
using engine::ConstraintType;
using engine::DayIdx;
using engine::ResourceKind;
using engine::Scene;
using engine::SceneIdx;
using engine::StatusCode;

// What a hard constraint checks here.
enum class Rule : std::uint8_t {
    ActorAvailable,
    LocationAvailable,
    ActorInContract,
    DependencyOrder,
    DayLength,
    ActorRest,
    DaylightWindow,
    PermitRestrictions
};

// The rule a hard spec stands for, or nothing when this validator has no check for it.
std::optional<Rule> rule_of(const ConstraintSpec& spec) noexcept {
    switch (spec.type()) {
        case ConstraintType::Availability: {
            const engine::AvailabilityParams* params = spec.params_as<engine::AvailabilityParams>();
            if (params == nullptr) {
                return std::nullopt;
            }
            if (params->kind == ResourceKind::Actor) {
                return Rule::ActorAvailable;
            }
            if (params->kind == ResourceKind::Location) {
                return Rule::LocationAvailable;
            }
            return std::nullopt;  // crew and equipment: no data in the instance yet
        }
        case ConstraintType::ContractWindow:
            return Rule::ActorInContract;
        case ConstraintType::Dependencies:
            return Rule::DependencyOrder;
        case ConstraintType::DailyHourLimit:
            return Rule::DayLength;
        case ConstraintType::Turnaround:
            return Rule::ActorRest;
        case ConstraintType::DaylightWindow:
            return Rule::DaylightWindow;
        case ConstraintType::PermitRestrictions:
            return Rule::PermitRestrictions;
        default:
            return std::nullopt;
    }
}

bool has_reserved_prefix(const std::string& tag) noexcept {
    return tag.compare(0, kReservedTagPrefix.size(), kReservedTagPrefix) == 0;
}

// TODO(M4-29): pass the display name when the instance carries one. The model read here has only
// external ids, so the text names an actor or a location by its id and kind.
explain::Named named(const engine::Actor& actor) {
    return explain::Named{std::string(actor.external_id()), std::string()};
}

explain::Named named(const engine::Location& location) {
    return explain::Named{std::string(location.external_id()), std::string()};
}

void add(std::vector<Violation>& out, const std::string& tag, const Scene& scene,
         std::string explain) {
    out.push_back(Violation{tag, scene.external_id, std::move(explain)});
}

// ---- Rules about one scene on one day ----------------------------------------------------------

void check_actors_available(const engine::ProblemInstance& problem, const Scene& scene, DayIdx day,
                            const std::string& tag, std::vector<Violation>& out) {
    for (const ActorIdx actor : scene.actors) {
        const engine::Actor& who = problem.actors()[actor.index()];
        if (!who.is_available(day)) {
            add(out, tag, scene,
                explain::actor_unavailable(scene.external_id, day.value(), named(who)));
        }
    }
}

void check_location_available(const engine::ProblemInstance& problem, const Scene& scene,
                              DayIdx day, const std::string& tag, std::vector<Violation>& out) {
    const engine::Location& place = problem.locations()[scene.location.index()];
    if (!place.is_available(day)) {
        add(out, tag, scene,
            explain::location_unavailable(scene.external_id, day.value(), named(place)));
    }
}

void check_actors_in_contract(const engine::ProblemInstance& problem, const Scene& scene,
                              DayIdx day, const std::string& tag, std::vector<Violation>& out) {
    for (const ActorIdx actor : scene.actors) {
        const engine::Actor& who = problem.actors()[actor.index()];
        if (!who.is_within_contract(day)) {
            add(out, tag, scene,
                explain::actor_outside_contract(scene.external_id, day.value(), named(who)));
        }
    }
}

// ---- Daylight window ----------------------------------------------------------------------------
//
// Written from the rule in docs/specs/constraints.md, not from the evaluator. A scene with a
// daylight rule of its own, or at a location that has one, is shot inside the day's light: the slot
// starts at or after sunrise + minutes_after_sunrise and ends at or before sunset -
// minutes_before_sunset (both ends inclusive). Sunrise and sunset are the calendar's for that day;
// with none, a scene that has a rule is one violation (however many rules it has). Own rule is
// reported first, then the location's, each only when broken. A scene with no rule anywhere is
// never reported.
void check_daylight_rule(const engine::DaylightWindow& rule, const engine::Interval& light,
                         const engine::Slot& slot, const Scene& scene, DayIdx day,
                         const std::optional<explain::Named>& location, const std::string& tag,
                         std::vector<Violation>& out) {
    const std::int32_t from = light.start().value() + rule.minutes_after_sunrise;
    const std::int32_t to = light.end().value() - rule.minutes_before_sunset;
    if (slot.start_minute >= from && slot.end_minute <= to) {
        return;
    }
    add(out, tag, scene,
        explain::outside_daylight(scene.external_id, day.value(), slot.start_minute,
                                  slot.end_minute, from, to, location));
}

void check_daylight(const engine::ProblemInstance& problem, const Scene& scene,
                    const engine::Slot& slot, DayIdx day, const std::string& tag,
                    std::vector<Violation>& out) {
    const engine::Location& place = problem.locations()[scene.location.index()];
    if (!scene.daylight.has_value() && !place.daylight().has_value()) {
        return;
    }
    const std::optional<engine::Interval> light = problem.calendar().daylight_for_day(day);
    if (!light.has_value()) {
        add(out, tag, scene, explain::no_daylight_data(scene.external_id, day.value()));
        return;
    }
    if (scene.daylight.has_value()) {
        check_daylight_rule(*scene.daylight, *light, slot, scene, day, std::nullopt, tag, out);
    }
    if (place.daylight().has_value()) {
        check_daylight_rule(*place.daylight(), *light, slot, scene, day, named(place), tag, out);
    }
}

// ---- Permit restrictions ------------------------------------------------------------------------
//
// Written from the rule in docs/specs/constraints.md, not from the evaluator. A location's permit
// has permitted dates and permitted time windows; an empty list restricts nothing on its axis. A
// scene is shot legally when its day is in a permitted date range (or there are none) and its slot
// [start, end) lies inside the union of the permitted windows (or there are none). Windows that
// touch or overlap are one window. A day outside the permitted dates is one violation and the
// hours are not judged on top of it.
std::vector<std::pair<std::int32_t, std::int32_t>> joined_windows(
    const std::vector<engine::Interval>& windows) {
    std::vector<std::pair<std::int32_t, std::int32_t>> sorted;
    for (const engine::Interval& w : windows) {
        sorted.emplace_back(w.start().value(), w.end().value());
    }
    std::sort(sorted.begin(), sorted.end());
    std::vector<std::pair<std::int32_t, std::int32_t>> joined;
    for (const auto& w : sorted) {
        if (!joined.empty() && w.first <= joined.back().second) {
            joined.back().second = std::max(joined.back().second, w.second);
        } else {
            joined.push_back(w);
        }
    }
    return joined;
}

void check_permit(const engine::ProblemInstance& problem, const Scene& scene,
                  const engine::Slot& slot, DayIdx day, const std::string& tag,
                  std::vector<Violation>& out) {
    const engine::Location& place = problem.locations()[scene.location.index()];
    const engine::PermitRules& permit = place.permit();
    if (!permit.permitted_dates.empty()) {
        const bool listed = std::any_of(
            permit.permitted_dates.begin(), permit.permitted_dates.end(),
            [&](const engine::DayRange& r) {
                return r.start().value() <= day.value() && day.value() < r.end().value();
            });
        if (!listed) {
            add(out, tag, scene,
                explain::day_not_permitted(scene.external_id, day.value(), named(place)));
            return;
        }
    }
    if (permit.time_windows.empty()) {
        return;
    }
    const auto windows = joined_windows(permit.time_windows);
    const bool inside = std::any_of(windows.begin(), windows.end(), [&](const auto& w) {
        return w.first <= slot.start_minute && slot.end_minute <= w.second;
    });
    if (!inside) {
        add(out, tag, scene,
            explain::outside_permit_hours(scene.external_id, day.value(), slot.start_minute,
                                          slot.end_minute, named(place), windows));
    }
}

void check_scene_day_rule(Rule rule, const engine::ProblemInstance& problem,
                          const engine::Schedule& schedule, const std::string& tag,
                          std::vector<Violation>& out) {
    for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
        const DayIdx day{d};
        for (const engine::Slot& slot : schedule.slots_of(day)) {
            const Scene& scene = problem.scenes()[slot.scene.index()];
            switch (rule) {
                case Rule::ActorAvailable:
                    check_actors_available(problem, scene, day, tag, out);
                    break;
                case Rule::LocationAvailable:
                    check_location_available(problem, scene, day, tag, out);
                    break;
                case Rule::ActorInContract:
                    check_actors_in_contract(problem, scene, day, tag, out);
                    break;
                case Rule::DaylightWindow:
                    check_daylight(problem, scene, slot, day, tag, out);
                    break;
                case Rule::PermitRestrictions:
                    check_permit(problem, scene, slot, day, tag, out);
                    break;
                case Rule::DependencyOrder:
                case Rule::DayLength:
                case Rule::ActorRest:
                    break;  // not a rule about one scene on one day
            }
        }
    }
}

// ---- Dependencies -------------------------------------------------------------------------------

// The first scene is shot strictly before the second: an earlier day, or the same day at a lower
// position in the running order.
bool shot_before(const engine::ScenePosition& first, const engine::ScenePosition& second) noexcept {
    if (first.day.value() != second.day.value()) {
        return first.day.value() < second.day.value();
    }
    return first.position < second.position;
}

void check_dependencies(const engine::ProblemInstance& problem, const engine::Schedule& schedule,
                        const std::string& tag, std::vector<Violation>& out) {
    for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
        const std::optional<engine::ScenePosition> own = schedule.locate(SceneIdx{i});
        if (!own) {
            continue;  // unplaced scenes are reported as such, not as a dependency breach
        }
        const Scene& scene = problem.scenes()[static_cast<std::size_t>(i)];
        for (const SceneIdx dependency : scene.dependencies) {
            const std::optional<engine::ScenePosition> earlier = schedule.locate(dependency);
            if (earlier && !shot_before(*earlier, *own)) {
                const std::string& earlier_id = problem.scenes()[dependency.index()].external_id;
                add(out, tag, scene,
                    earlier->day.value() == own->day.value()
                        ? explain::dependency_later_same_day(scene.external_id, earlier_id,
                                                             own->day.value())
                        : explain::dependency_on_later_day(scene.external_id, own->day.value(),
                                                           earlier_id, earlier->day.value()));
            }
        }
    }
}

// ---- Daily hour limit ---------------------------------------------------------------------------
//
// Written from the rule in docs/specs/constraints.md, not from the evaluator. On a shooting day (a
// day with a slot) the work is counted scene by scene in running order:
//     each scene's duration; plus its setup when it starts a location visit (the first scene of the
//     day, or a different location from the scene before it), the location's own figure or else the
//     calendar's; plus the calendar's transition time between it and the scene before; plus, once,
//     the meal minutes the calendar takes that day.
// The most the day allows is the calendar's capacity that day, plus those same meal minutes, plus
// its overtime limit (the limit `compute_day_overtime` measures against, ADR 0015). A shooting day
// on a day the calendar does not work is a breach too. The running total only grows, so the day is
// over the limit exactly when the scene that first takes it past the limit exists: that scene is
// reported.
void check_day_length(const engine::ProblemInstance& problem, const engine::Schedule& schedule,
                      const std::string& tag, std::vector<Violation>& out) {
    const engine::ProductionCalendar& calendar = problem.calendar();
    for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
        const DayIdx day{d};
        const std::vector<engine::Slot>& slots = schedule.slots_of(day);
        if (slots.empty()) {
            continue;
        }
        if (!calendar.is_working_day(day)) {
            const Scene& first = problem.scenes()[slots.front().scene.index()];
            add(out, tag, first, explain::day_not_worked(first.external_id, d));
            continue;
        }
        const std::int64_t meals = calendar.meal_minutes_for_day(day);
        const std::int64_t allowed = static_cast<std::int64_t>(calendar.day_capacity_minutes(day)) +
                                     meals + calendar.overtime_limit_minutes();

        std::int64_t running = meals;
        const Scene* over = nullptr;  // the first scene that takes the day past `allowed`
        std::int32_t previous_location = -1;
        for (std::size_t k = 0; k < slots.size(); ++k) {
            const Scene& scene = problem.scenes()[slots[k].scene.index()];
            running += scene.duration_minutes;
            if (k > 0) {
                running += calendar.buffers().transition_minutes;
            }
            if (scene.location.value() != previous_location) {
                const engine::Location& place = problem.locations()[scene.location.index()];
                running += place.stated_setup_minutes().value_or(calendar.buffers().setup_minutes);
                previous_location = scene.location.value();
            }
            if (over == nullptr && running > allowed) {
                over = &scene;
            }
        }
        if (over != nullptr) {
            add(out, tag, *over, explain::day_too_long(over->external_id, d, running, allowed));
        }
    }
}

// ---- Turnaround ---------------------------------------------------------------------------------
//
// Written from the rule in docs/specs/constraints.md, not from the evaluator. For each actor, on
// each day the actor has a scene: the call is the earliest start and the wrap the latest end among
// the actor's scenes that day. Between two consecutive working days of the actor the rest is
//     (later day - earlier day) x 1440 + call - wrap     minutes,
// and it must be at least the calendar's minimum turnaround (0: no rule). One violation for each
// pair that is too short, on the scene that holds the later call.
void check_turnaround(const engine::ProblemInstance& problem, const engine::Schedule& schedule,
                      const std::string& tag, std::vector<Violation>& out) {
    const std::int64_t minimum = problem.calendar().min_turnaround_minutes();
    if (minimum == 0) {
        return;
    }
    for (std::size_t actor = 0; actor < problem.actors().size(); ++actor) {
        bool seen = false;
        std::int32_t last_day = 0;
        std::int32_t last_wrap = 0;
        for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
            bool works = false;
            std::int32_t call = 0;
            std::int32_t wrap = 0;
            const Scene* call_scene = nullptr;
            for (const engine::Slot& slot : schedule.slots_of(DayIdx{d})) {
                const Scene& scene = problem.scenes()[slot.scene.index()];
                const bool needed =
                    std::any_of(scene.actors.begin(), scene.actors.end(),
                                [&](const ActorIdx a) { return a.index() == actor; });
                if (!needed) {
                    continue;
                }
                if (!works || slot.start_minute < call) {
                    call = slot.start_minute;
                    call_scene = &scene;
                }
                if (!works || slot.end_minute > wrap) {
                    wrap = slot.end_minute;
                }
                works = true;
            }
            if (!works) {
                continue;
            }
            if (seen) {
                const std::int64_t rest =
                    static_cast<std::int64_t>(d - last_day) * 1440 + call - last_wrap;
                if (rest < minimum) {
                    add(out, tag, *call_scene,
                        explain::turnaround_too_short(call_scene->external_id, d,
                                                      named(problem.actors()[actor]), last_day,
                                                      rest, minimum));
                }
            }
            seen = true;
            last_day = d;
            last_wrap = wrap;
        }
    }
}

engine::Status refuse(std::string message, std::string context) {
    return engine::Status::error(StatusCode::InvalidArgument, std::move(message),
                                 std::move(context));
}

}  // namespace

engine::Result<std::vector<Violation>> validate(const engine::ProblemInstance& problem,
                                                const engine::ConstraintSet& constraints,
                                                const engine::Schedule& schedule) noexcept {
    if (schedule.day_count() != problem.day_count() ||
        schedule.scene_count() != problem.scene_count()) {
        return refuse("the schedule does not have this instance's days and scenes",
                      "validator: schedule has " + std::to_string(schedule.day_count()) +
                          " days and " + std::to_string(schedule.scene_count()) +
                          " scenes, instance has " + std::to_string(problem.day_count()) + " and " +
                          std::to_string(problem.scene_count()));
    }

    // Every constraint is accepted or refused before anything is judged, so a constraint that
    // cannot be checked is never left out of an answer that looks complete.
    std::vector<std::pair<const ConstraintSpec*, Rule>> rules;
    for (const ConstraintSpec& spec : constraints.constraints()) {
        if (has_reserved_prefix(spec.tag())) {
            return refuse("the tag is reserved for built-in checks",
                          "validator: constraint " + spec.tag());
        }
        if (!spec.is_hard()) {
            continue;
        }
        const std::optional<Rule> rule = rule_of(spec);
        if (!rule) {
            return refuse("the validator has no check for this hard constraint yet",
                          "validator: constraint " + spec.tag());
        }
        rules.emplace_back(&spec, *rule);
    }

    std::vector<Violation> out;
    for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
        if (!schedule.is_scheduled(SceneIdx{i})) {
            const Scene& scene = problem.scenes()[static_cast<std::size_t>(i)];
            add(out, std::string(kUnplacedTag), scene, explain::unplaced(scene.external_id));
        }
    }
    for (const auto& [spec, rule] : rules) {
        if (rule == Rule::DependencyOrder) {
            check_dependencies(problem, schedule, spec->tag(), out);
        } else if (rule == Rule::DayLength) {
            check_day_length(problem, schedule, spec->tag(), out);
        } else if (rule == Rule::ActorRest) {
            check_turnaround(problem, schedule, spec->tag(), out);
        } else {
            check_scene_day_rule(rule, problem, schedule, spec->tag(), out);
        }
    }
    return out;
}

}  // namespace cuecut::validator
