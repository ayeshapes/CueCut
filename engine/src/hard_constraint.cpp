#include "cuecut/engine/hard_constraint.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/location.hpp"
#include "cuecut/engine/production_calendar.hpp"
#include "cuecut/engine/scene.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

// The schedule has this problem's days and scenes.
bool fits(const ProblemInstance& problem, const Schedule& schedule) noexcept {
    return schedule.day_count() == problem.day_count() &&
           schedule.scene_count() == problem.scene_count();
}

// Schedule::add_scene would take the placement (docs/specs/schedule.md).
bool addable(const ProblemInstance& problem, const Schedule& schedule,
             const Placement& placement) noexcept {
    const Slot& slot = placement.slot;
    return fits(problem, schedule) && slot.scene.valid() &&
           slot.scene.value() < schedule.scene_count() && !schedule.is_scheduled(slot.scene) &&
           schedule.has_day(placement.day) && placement.position >= 0 &&
           placement.position <=
               static_cast<std::int32_t>(schedule.slots_of(placement.day).size()) &&
           slot.start_minute >= 0 && slot.start_minute < slot.end_minute &&
           slot.end_minute <= kMinutesPerDay;
}

std::string at(const std::string& scene, DayIdx day) {
    return "scene " + scene + " on day " + std::to_string(day.value());
}

// A rule about one scene on one day: no other scene, no running order.
class SceneDayConstraint : public HardConstraint {
protected:
    using HardConstraint::HardConstraint;

private:
    [[nodiscard]] virtual bool allows(const ProblemInstance& problem, SceneIdx scene,
                                      DayIdx day) const noexcept = 0;
    // One text per breach of the rule by `scene` on `day`, each starting with the scene and day.
    [[nodiscard]] virtual std::vector<std::string> why_not(const ProblemInstance& problem,
                                                           SceneIdx scene, DayIdx day) const = 0;

    bool check_schedule(const ProblemInstance& problem,
                        const Schedule& schedule) const noexcept final {
        for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
            for (const Slot& slot : schedule.slots_of(DayIdx{d})) {
                if (!allows(problem, slot.scene, DayIdx{d})) {
                    return false;
                }
            }
        }
        return true;
    }

    bool check_placement(const ProblemInstance& problem, const Schedule&,
                         const Placement& placement) const noexcept final {
        return allows(problem, placement.slot.scene, placement.day);
    }

    std::vector<std::string> breaches(const ProblemInstance& problem,
                                      const Schedule& schedule) const final {
        std::vector<std::string> out;
        for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
            for (const Slot& slot : schedule.slots_of(DayIdx{d})) {
                if (!allows(problem, slot.scene, DayIdx{d})) {
                    for (std::string& text : why_not(problem, slot.scene, DayIdx{d})) {
                        out.push_back(std::move(text));
                    }
                }
            }
        }
        return out;
    }
};

const Scene& scene_of(const ProblemInstance& problem, SceneIdx scene) noexcept {
    return problem.scenes()[scene.index()];
}

// Availability of every actor of a scene.
class ActorAvailability final : public SceneDayConstraint {
public:
    explicit ActorAvailability(std::string tag)
        : SceneDayConstraint(ConstraintType::Availability, std::move(tag)) {}

private:
    bool allows(const ProblemInstance& problem, SceneIdx scene,
                DayIdx day) const noexcept override {
        for (const ActorIdx actor : scene_of(problem, scene).actors) {
            if (!problem.actors()[actor.index()].is_available(day)) {
                return false;
            }
        }
        return true;
    }
    std::vector<std::string> why_not(const ProblemInstance& problem, SceneIdx scene,
                                     DayIdx day) const override {
        std::vector<std::string> out;
        const Scene& s = scene_of(problem, scene);
        for (const ActorIdx actor : s.actors) {
            const Actor& a = problem.actors()[actor.index()];
            if (!a.is_available(day)) {
                out.push_back(at(s.external_id, day) + ": actor " + a.external_id() +
                              " is not available");
            }
        }
        return out;
    }
    std::string rule() const override {
        return "Every actor of a scene must be available on the day the scene is shot.";
    }
};

// Availability of the location of a scene.
class LocationAvailability final : public SceneDayConstraint {
public:
    explicit LocationAvailability(std::string tag)
        : SceneDayConstraint(ConstraintType::Availability, std::move(tag)) {}

private:
    bool allows(const ProblemInstance& problem, SceneIdx scene,
                DayIdx day) const noexcept override {
        return problem.locations()[scene_of(problem, scene).location.index()].is_available(day);
    }
    std::vector<std::string> why_not(const ProblemInstance& problem, SceneIdx scene,
                                     DayIdx day) const override {
        const Scene& s = scene_of(problem, scene);
        return {at(s.external_id, day) + ": location " +
                problem.locations()[s.location.index()].external_id() + " is not available"};
    }
    std::string rule() const override {
        return "The location of a scene must be available on the day the scene is shot.";
    }
};

// Every actor of a scene is inside their contract on its day.
class ContractWindow final : public SceneDayConstraint {
public:
    explicit ContractWindow(std::string tag)
        : SceneDayConstraint(ConstraintType::ContractWindow, std::move(tag)) {}

private:
    bool allows(const ProblemInstance& problem, SceneIdx scene,
                DayIdx day) const noexcept override {
        for (const ActorIdx actor : scene_of(problem, scene).actors) {
            if (!problem.actors()[actor.index()].is_within_contract(day)) {
                return false;
            }
        }
        return true;
    }
    std::vector<std::string> why_not(const ProblemInstance& problem, SceneIdx scene,
                                     DayIdx day) const override {
        std::vector<std::string> out;
        const Scene& s = scene_of(problem, scene);
        for (const ActorIdx actor : s.actors) {
            const Actor& a = problem.actors()[actor.index()];
            if (!a.is_within_contract(day)) {
                out.push_back(at(s.external_id, day) + ": actor " + a.external_id() +
                              " is outside the contract");
            }
        }
        return out;
    }
    std::string rule() const override {
        return "Every actor of a scene must be within their contract on the day the scene is shot.";
    }
};

// `a` is shot strictly before `b`: an earlier day, or the same day and an earlier slot.
bool is_before(const ScenePosition& a, const ScenePosition& b) noexcept {
    return a.day.value() < b.day.value() ||
           (a.day.value() == b.day.value() && a.position < b.position);
}

// A scene comes after every scene it depends on.
class Dependencies final : public HardConstraint {
public:
    explicit Dependencies(std::string tag)
        : HardConstraint(ConstraintType::Dependencies, std::move(tag)) {}

private:
    bool check_schedule(const ProblemInstance& problem,
                        const Schedule& schedule) const noexcept override {
        for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
            const std::optional<ScenePosition> self = schedule.locate(SceneIdx{i});
            if (!self) {
                continue;
            }
            for (const SceneIdx dependency :
                 problem.scenes()[static_cast<std::size_t>(i)].dependencies) {
                const std::optional<ScenePosition> before = schedule.locate(dependency);
                if (before && !is_before(*before, *self)) {
                    return false;
                }
            }
        }
        return true;
    }

    // The new slot goes to (day, position): slots of that day from `position` on move one place
    // down. So a placed scene on the same day is before the new one when its position is below
    // `position`, and after it when its position is `position` or more.
    bool check_placement(const ProblemInstance& problem, const Schedule& schedule,
                         const Placement& placement) const noexcept override {
        const SceneIdx added = placement.slot.scene;
        for (const SceneIdx dependency : scene_of(problem, added).dependencies) {
            const std::optional<ScenePosition> before = schedule.locate(dependency);
            if (before && !(before->day.value() < placement.day.value() ||
                            (before->day.value() == placement.day.value() &&
                             before->position < placement.position))) {
                return false;
            }
        }
        for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
            const std::optional<ScenePosition> after = schedule.locate(SceneIdx{i});
            if (!after) {
                continue;
            }
            for (const SceneIdx dependency :
                 problem.scenes()[static_cast<std::size_t>(i)].dependencies) {
                if (dependency == added && !(placement.day.value() < after->day.value() ||
                                             (placement.day.value() == after->day.value() &&
                                              placement.position <= after->position))) {
                    return false;
                }
            }
        }
        return true;
    }

    std::string rule() const override {
        return "A scene must be shot after every scene it depends on: on a later day, or later in "
               "the same day.";
    }

    std::vector<std::string> breaches(const ProblemInstance& problem,
                                      const Schedule& schedule) const override {
        std::vector<std::string> out;
        for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
            const std::optional<ScenePosition> self = schedule.locate(SceneIdx{i});
            if (!self) {
                continue;
            }
            const Scene& scene = problem.scenes()[static_cast<std::size_t>(i)];
            for (const SceneIdx dependency : scene.dependencies) {
                const std::optional<ScenePosition> before = schedule.locate(dependency);
                if (before && !is_before(*before, *self)) {
                    out.push_back("scene " + scene.external_id + " (day " +
                                  std::to_string(self->day.value()) + ", slot " +
                                  std::to_string(self->position) +
                                  ") is not after its dependency " +
                                  scene_of(problem, dependency).external_id + " (day " +
                                  std::to_string(before->day.value()) + ", slot " +
                                  std::to_string(before->position) + ")");
                }
            }
        }
        return out;
    }
};

// The slots of one day in running order, optionally with one more slot inserted at `position`
// (a placement not yet added), so that can_place needs no copy of the day.
class DaySlots {
public:
    explicit DaySlots(const std::vector<Slot>& slots) noexcept : slots_(slots) {}
    DaySlots(const std::vector<Slot>& slots, const Slot& added, std::int32_t position) noexcept
        : slots_(slots), added_(&added), position_(position) {}

    [[nodiscard]] std::int32_t size() const noexcept {
        return static_cast<std::int32_t>(slots_.size()) + (added_ != nullptr ? 1 : 0);
    }
    [[nodiscard]] const Slot& operator[](std::int32_t k) const noexcept {
        if (added_ == nullptr || k < position_) {
            return slots_[static_cast<std::size_t>(k)];
        }
        return k == position_ ? *added_ : slots_[static_cast<std::size_t>(k - 1)];
    }

private:
    const std::vector<Slot>& slots_;
    const Slot* added_ = nullptr;
    std::int32_t position_ = 0;
};

// What a shooting day asks of the calendar, in minutes (docs/specs/constraints.md, "Daily hour
// limit"). `meals` is on both sides of the comparison: the calendar's capacity is net of the meals
// it takes, so the day's allowance adds them back, exactly as `compute_day_overtime` does.
struct DayLoad {
    std::int64_t scenes = 0;       // sum of the scenes' duration_minutes
    std::int64_t setup = 0;        // one setup per location visit
    std::int64_t transitions = 0;  // calendar transition_minutes between consecutive scenes
    std::int64_t meals = 0;        // meal_minutes_for_day

    [[nodiscard]] std::int64_t total() const noexcept {
        return scenes + setup + transitions + meals;
    }
};

struct DayAllowance {
    std::int64_t regular = 0;   // day_capacity_minutes + meal_minutes_for_day
    std::int64_t overtime = 0;  // overtime_limit_minutes

    [[nodiscard]] std::int64_t total() const noexcept { return regular + overtime; }
};

DayLoad load_of(const ProblemInstance& problem, DayIdx day, const DaySlots& slots) noexcept {
    const ProductionCalendar& calendar = problem.calendar();
    DayLoad load;
    load.meals = calendar.meal_minutes_for_day(day);
    std::int32_t previous_location = -1;
    for (std::int32_t k = 0; k < slots.size(); ++k) {
        const Scene& scene = problem.scenes()[slots[k].scene.index()];
        load.scenes += scene.duration_minutes;
        if (k == 0 || scene.location.value() != previous_location) {
            const Location& place = problem.locations()[scene.location.index()];
            load.setup += place.stated_setup_minutes().value_or(calendar.buffers().setup_minutes);
        }
        if (k > 0) {
            load.transitions += calendar.buffers().transition_minutes;
        }
        previous_location = scene.location.value();
    }
    return load;
}

DayAllowance allowance_of(const ProblemInstance& problem, DayIdx day) noexcept {
    const ProductionCalendar& calendar = problem.calendar();
    return DayAllowance{static_cast<std::int64_t>(calendar.day_capacity_minutes(day)) +
                            calendar.meal_minutes_for_day(day),
                        calendar.overtime_limit_minutes()};
}

// A day with no slot is not a shooting day and asks nothing. A shooting day on a day the calendar
// does not work is a breach, as in `compute_day_overtime`; otherwise the load fits the allowance.
bool day_fits(const ProblemInstance& problem, DayIdx day, const DaySlots& slots) noexcept {
    if (slots.size() == 0) {
        return true;
    }
    if (!problem.calendar().is_working_day(day)) {
        return false;
    }
    return load_of(problem, day, slots).total() <= allowance_of(problem, day).total();
}

std::string scene_list(const ProblemInstance& problem, const std::vector<Slot>& slots) {
    std::string out;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        out += (i == 0 ? "" : ", ") + scene_of(problem, slots[i].scene).external_id;
    }
    return out;
}

// On every shooting day the work fits the calendar's regular day plus its allowed overtime. The
// limit is the one `compute_day_overtime` uses (ADR 0015), so a day this accepts is a day that can
// be priced, and a day this refuses is the day `cost` refuses. The parameters of the spec
// (`DailyHourLimitParams`) are validated by `ConstraintSpec` and carried; the calendar defines the
// limit (docs/specs/constraints.md).
class DailyHourLimit final : public HardConstraint {
public:
    explicit DailyHourLimit(std::string tag)
        : HardConstraint(ConstraintType::DailyHourLimit, std::move(tag)) {}

private:
    bool check_schedule(const ProblemInstance& problem,
                        const Schedule& schedule) const noexcept override {
        for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
            if (!day_fits(problem, DayIdx{d}, DaySlots{schedule.slots_of(DayIdx{d})})) {
                return false;
            }
        }
        return true;
    }

    bool check_placement(const ProblemInstance& problem, const Schedule& schedule,
                         const Placement& placement) const noexcept override {
        return day_fits(
            problem, placement.day,
            DaySlots{schedule.slots_of(placement.day), placement.slot, placement.position});
    }

    std::string rule() const override {
        return "On every shooting day, the scene durations plus setup, the transitions between "
               "scenes and the meal breaks must fit within the calendar's regular day plus its "
               "allowed overtime.";
    }

    std::vector<std::string> breaches(const ProblemInstance& problem,
                                      const Schedule& schedule) const override {
        std::vector<std::string> out;
        for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
            const DayIdx day{d};
            const std::vector<Slot>& slots = schedule.slots_of(day);
            if (slots.empty() || day_fits(problem, day, DaySlots{slots})) {
                continue;
            }
            const std::string where =
                "day " + std::to_string(d) + " (scenes " + scene_list(problem, slots) + ")";
            if (!problem.calendar().is_working_day(day)) {
                out.push_back(where + ": the calendar does not work this day");
                continue;
            }
            const DayLoad load = load_of(problem, day, DaySlots{slots});
            const DayAllowance allowed = allowance_of(problem, day);
            out.push_back(where + ": needs " + std::to_string(load.total()) + " minutes (scenes " +
                          std::to_string(load.scenes) + ", setup " + std::to_string(load.setup) +
                          ", transitions " + std::to_string(load.transitions) + ", meals " +
                          std::to_string(load.meals) + ") but at most " +
                          std::to_string(allowed.total()) + " are allowed (regular day " +
                          std::to_string(allowed.regular) + " plus " +
                          std::to_string(allowed.overtime) + " overtime)");
        }
        return out;
    }
};

// ---- Turnaround
// ----------------------------------------------------------------------------------

// What an actor does on one day: the earliest call (start of their first scene) and the latest wrap
// (end of their last scene), with the scenes that give them. `works` is false when no scene of the
// actor is on the day.
struct ActorDay {
    bool works = false;
    std::int32_t call = 0;
    std::int32_t wrap = 0;
    std::int32_t call_scene = -1;  // scene index of the earliest call
    std::int32_t wrap_scene = -1;  // scene index of the latest wrap
};

bool needs_actor(const Scene& scene, std::int32_t actor) noexcept {
    for (const ActorIdx a : scene.actors) {
        if (a.value() == actor) {
            return true;
        }
    }
    return false;
}

void take_slot(const ProblemInstance& problem, const Slot& slot, std::int32_t actor,
               ActorDay& day) noexcept {
    if (!needs_actor(problem.scenes()[slot.scene.index()], actor)) {
        return;
    }
    if (!day.works || slot.start_minute < day.call) {
        day.call = slot.start_minute;
        day.call_scene = slot.scene.value();
    }
    if (!day.works || slot.end_minute > day.wrap) {
        day.wrap = slot.end_minute;
        day.wrap_scene = slot.scene.value();
    }
    day.works = true;
}

// `extra` is a slot not yet in the schedule (a placement), counted as if it were on this day.
ActorDay actor_day(const ProblemInstance& problem, const std::vector<Slot>& slots,
                   std::int32_t actor, const Slot* extra = nullptr) noexcept {
    ActorDay day;
    for (const Slot& slot : slots) {
        take_slot(problem, slot, actor, day);
    }
    if (extra != nullptr) {
        take_slot(problem, *extra, actor, day);
    }
    return day;
}

// Minutes from the earlier day's wrap to the later day's call (docs/specs/constraints.md).
std::int64_t rest_between(std::int32_t earlier_day, const ActorDay& earlier, std::int32_t later_day,
                          const ActorDay& later) noexcept {
    return static_cast<std::int64_t>(later_day - earlier_day) * 1440 + later.call - earlier.wrap;
}

// The gap between an actor's wrap on one working day and their call on the next working day is at
// least the calendar's minimum turnaround; 0 means no rule. Only consecutive working days of an
// actor are compared. The calendar defines the minimum; the spec's TurnaroundParams are validated
// and carried (docs/specs/constraints.md).
class Turnaround final : public HardConstraint {
public:
    explicit Turnaround(std::string tag)
        : HardConstraint(ConstraintType::Turnaround, std::move(tag)) {}

private:
    bool check_schedule(const ProblemInstance& problem,
                        const Schedule& schedule) const noexcept override {
        const std::int64_t minimum = problem.calendar().min_turnaround_minutes();
        if (minimum == 0) {
            return true;
        }
        for (std::int32_t a = 0; a < static_cast<std::int32_t>(problem.actors().size()); ++a) {
            std::int32_t previous_day = -1;
            ActorDay previous;
            for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
                const ActorDay today = actor_day(problem, schedule.slots_of(DayIdx{d}), a);
                if (!today.works) {
                    continue;
                }
                if (previous_day >= 0 && rest_between(previous_day, previous, d, today) < minimum) {
                    return false;
                }
                previous_day = d;
                previous = today;
            }
        }
        return true;
    }

    // Both neighbours of the inserted slot are looked at, for each actor of the scene: the actor's
    // previous working day against the placed day, and the placed day against their next one. The
    // placed day already counts the slot, so an actor who works that day anyway gets a new wrap
    // and call. Other pairs are unchanged, and `can_place` is only asked of a satisfied schedule.
    bool check_placement(const ProblemInstance& problem, const Schedule& schedule,
                         const Placement& placement) const noexcept override {
        const std::int64_t minimum = problem.calendar().min_turnaround_minutes();
        if (minimum == 0) {
            return true;
        }
        const std::int32_t placed = placement.day.value();
        const Scene& scene = problem.scenes()[placement.slot.scene.index()];
        for (const ActorIdx who : scene.actors) {
            const std::int32_t a = who.value();
            const ActorDay here =
                actor_day(problem, schedule.slots_of(placement.day), a, &placement.slot);
            for (std::int32_t d = placed - 1; d >= 0; --d) {
                const ActorDay before = actor_day(problem, schedule.slots_of(DayIdx{d}), a);
                if (before.works) {
                    if (rest_between(d, before, placed, here) < minimum) {
                        return false;
                    }
                    break;
                }
            }
            for (std::int32_t d = placed + 1; d < schedule.day_count(); ++d) {
                const ActorDay after = actor_day(problem, schedule.slots_of(DayIdx{d}), a);
                if (after.works) {
                    if (rest_between(placed, here, d, after) < minimum) {
                        return false;
                    }
                    break;
                }
            }
        }
        return true;
    }

    std::string rule() const override {
        return "The gap between an actor's wrap on one working day and their call on the next "
               "working day must be at least the calendar's minimum turnaround (0 means no "
               "minimum).";
    }

    std::vector<std::string> breaches(const ProblemInstance& problem,
                                      const Schedule& schedule) const override {
        std::vector<std::string> out;
        const std::int64_t minimum = problem.calendar().min_turnaround_minutes();
        if (minimum == 0) {
            return out;
        }
        for (std::int32_t a = 0; a < static_cast<std::int32_t>(problem.actors().size()); ++a) {
            std::int32_t previous_day = -1;
            ActorDay previous;
            for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
                const ActorDay today = actor_day(problem, schedule.slots_of(DayIdx{d}), a);
                if (!today.works) {
                    continue;
                }
                if (previous_day >= 0) {
                    const std::int64_t rest = rest_between(previous_day, previous, d, today);
                    if (rest < minimum) {
                        out.push_back("actor " +
                                      problem.actors()[static_cast<std::size_t>(a)].external_id() +
                                      ": wraps on day " + std::to_string(previous_day) +
                                      " at minute " + std::to_string(previous.wrap) + " (scene " +
                                      scene_of(problem, SceneIdx{previous.wrap_scene}).external_id +
                                      ") and is next called on day " + std::to_string(d) +
                                      " at minute " + std::to_string(today.call) + " (scene " +
                                      scene_of(problem, SceneIdx{today.call_scene}).external_id +
                                      "): " + std::to_string(rest) + " minutes of rest, at least " +
                                      std::to_string(minimum) + " are required");
                    }
                }
                previous_day = d;
                previous = today;
            }
        }
        return out;
    }
};

// ---- DaylightWindow
// ---------------------------------------------------------------------------------

// A slot [start, end) on a day with `light` = [sunrise, sunset) respects `rule` when it starts no
// earlier than sunrise + minutes_after_sunrise and ends no later than sunset -
// minutes_before_sunset, both ends inclusive.
struct DaylightLimits {
    std::int32_t from = 0;
    std::int32_t to = 0;

    [[nodiscard]] bool allows(std::int32_t start, std::int32_t end) const noexcept {
        return start >= from && end <= to;
    }
};

DaylightLimits limits_of(const DaylightWindow& rule, const Interval& light) noexcept {
    return DaylightLimits{light.start().value() + rule.minutes_after_sunrise,
                          light.end().value() - rule.minutes_before_sunset};
}

// A scene with a rule of its own, or at a location with one, must be shot inside the daylight of
// its day; with both, inside both. A day with no sunrise and sunset in the calendar cannot satisfy
// a rule (a hard rule that cannot be checked is not quietly passed). A scene with no rule anywhere
// asks nothing, whatever the day has. Times are the slot's own minutes, so the rule is about one
// slot and no other. The calendar's data and the two rules' offsets are all the rule reads
// (docs/specs/constraints.md, "Daylight window rule").
class DaylightWindowRule final : public HardConstraint {
public:
    explicit DaylightWindowRule(std::string tag)
        : HardConstraint(ConstraintType::DaylightWindow, std::move(tag)) {}

private:
    static bool allows(const ProblemInstance& problem, const Slot& slot, DayIdx day) noexcept {
        const Scene& scene = scene_of(problem, slot.scene);
        const Location& place = problem.locations()[scene.location.index()];
        if (!scene.daylight.has_value() && !place.daylight().has_value()) {
            return true;
        }
        const std::optional<Interval> light = problem.calendar().daylight_for_day(day);
        if (!light.has_value()) {
            return false;
        }
        return (!scene.daylight.has_value() ||
                limits_of(*scene.daylight, *light).allows(slot.start_minute, slot.end_minute)) &&
               (!place.daylight().has_value() ||
                limits_of(*place.daylight(), *light).allows(slot.start_minute, slot.end_minute));
    }

    bool check_schedule(const ProblemInstance& problem,
                        const Schedule& schedule) const noexcept override {
        for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
            for (const Slot& slot : schedule.slots_of(DayIdx{d})) {
                if (!allows(problem, slot, DayIdx{d})) {
                    return false;
                }
            }
        }
        return true;
    }

    bool check_placement(const ProblemInstance& problem, const Schedule&,
                         const Placement& placement) const noexcept override {
        return allows(problem, placement.slot, placement.day);
    }

    std::string rule() const override {
        return "A scene with a daylight rule, its own or its location's, must start no earlier "
               "than "
               "sunrise plus the first offset and end no later than sunset minus the second, on "
               "the "
               "day it is shot; a day with no sunrise and sunset data cannot satisfy such a rule.";
    }

    // "shot from 389 to 449, but <whose> allows it only from 390 to 1140 (sunrise 360 plus 30,
    // sunset 1200 minus 60)", or "... leaves no time that day (from 960 to 600; ...)".
    static void add_breach(std::vector<std::string>& out, const std::string& where,
                           const Slot& slot, const std::string& whose, const DaylightWindow& rule,
                           const Interval& light) {
        const DaylightLimits limits = limits_of(rule, light);
        if (limits.allows(slot.start_minute, slot.end_minute)) {
            return;
        }
        const std::string sun = "sunrise " + std::to_string(light.start().value()) + " plus " +
                                std::to_string(rule.minutes_after_sunrise) + ", sunset " +
                                std::to_string(light.end().value()) + " minus " +
                                std::to_string(rule.minutes_before_sunset);
        const std::string shot = where + ": shot from " + std::to_string(slot.start_minute) +
                                 " to " + std::to_string(slot.end_minute) + ", but " + whose;
        if (limits.from >= limits.to) {
            out.push_back(shot + " leaves no time that day (from " + std::to_string(limits.from) +
                          " to " + std::to_string(limits.to) + "; " + sun + ")");
        } else {
            out.push_back(shot + " allows it only from " + std::to_string(limits.from) + " to " +
                          std::to_string(limits.to) + " (" + sun + ")");
        }
    }

    std::vector<std::string> breaches(const ProblemInstance& problem,
                                      const Schedule& schedule) const override {
        std::vector<std::string> out;
        for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
            const DayIdx day{d};
            const std::optional<Interval> light = problem.calendar().daylight_for_day(day);
            for (const Slot& slot : schedule.slots_of(day)) {
                const Scene& scene = scene_of(problem, slot.scene);
                const Location& place = problem.locations()[scene.location.index()];
                if (!scene.daylight.has_value() && !place.daylight().has_value()) {
                    continue;
                }
                const std::string where =
                    "scene " + scene.external_id + " on day " + std::to_string(d);
                if (!light.has_value()) {
                    out.push_back(where +
                                  ": has a daylight rule, but the calendar has no sunrise "
                                  "and sunset for that day");
                    continue;
                }
                if (scene.daylight.has_value()) {
                    add_breach(out, where, slot, "its own daylight rule", *scene.daylight, *light);
                }
                if (place.daylight().has_value()) {
                    add_breach(out, where, slot,
                               "the daylight rule of location " + place.external_id(),
                               *place.daylight(), *light);
                }
            }
        }
        return out;
    }
};

// ---- PermitRestrictions
// -------------------------------------------------------------------------------

// A scene is shot at a location only on a date its permit allows and inside one of its permitted
// time windows. An empty list of permitted dates, or of time windows, restricts nothing on that
// axis. Adjacent windows count as one. The slot's own minutes are judged, so the rule is about one
// slot and no other. The permit is the location's `is_permitted`; the rule adds nothing to it
// (docs/specs/constraints.md, "Permit rule").
class PermitRestrictionsRule final : public HardConstraint {
public:
    explicit PermitRestrictionsRule(std::string tag)
        : HardConstraint(ConstraintType::PermitRestrictions, std::move(tag)) {}

private:
    static bool dates_ok(const Location& place, DayIdx day) noexcept {
        const std::vector<DayRange>& dates = place.permit().permitted_dates;
        if (dates.empty()) {
            return true;
        }
        for (const DayRange& range : dates) {
            if (range.contains(day)) {
                return true;
            }
        }
        return false;
    }

    static bool allows(const ProblemInstance& problem, const Slot& slot, DayIdx day) noexcept {
        const Location& place = problem.locations()[scene_of(problem, slot.scene).location.index()];
        const Result<Interval> window =
            Interval::create(Minute{slot.start_minute}, Minute{slot.end_minute});
        return window.ok() && place.is_permitted(day, window.value());
    }

    bool check_schedule(const ProblemInstance& problem,
                        const Schedule& schedule) const noexcept override {
        for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
            for (const Slot& slot : schedule.slots_of(DayIdx{d})) {
                if (!allows(problem, slot, DayIdx{d})) {
                    return false;
                }
            }
        }
        return true;
    }

    bool check_placement(const ProblemInstance& problem, const Schedule&,
                         const Placement& placement) const noexcept override {
        return allows(problem, placement.slot, placement.day);
    }

    std::string rule() const override {
        return "A scene may be shot at a location only on a day its permit allows and inside one "
               "of its permitted time windows; a permit with no dates, or no windows, does not "
               "restrict that.";
    }

    std::vector<std::string> breaches(const ProblemInstance& problem,
                                      const Schedule& schedule) const override {
        std::vector<std::string> out;
        for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
            const DayIdx day{d};
            for (const Slot& slot : schedule.slots_of(day)) {
                if (allows(problem, slot, day)) {
                    continue;
                }
                const Scene& scene = scene_of(problem, slot.scene);
                const Location& place = problem.locations()[scene.location.index()];
                const std::string where =
                    "scene " + scene.external_id + " on day " + std::to_string(d);
                if (!dates_ok(place, day)) {
                    out.push_back(where + ": location " + place.external_id() +
                                  " has a permit that does not allow shooting on that day");
                    continue;
                }
                std::string windows;
                for (const Interval& w : place.permit().time_windows) {
                    windows += (windows.empty() ? "" : ", ") + std::to_string(w.start().value()) +
                               " to " + std::to_string(w.end().value());
                }
                out.push_back(where + ": shot from " + std::to_string(slot.start_minute) + " to " +
                              std::to_string(slot.end_minute) + ", but the permit of location " +
                              place.external_id() + " allows shooting only " + windows);
            }
        }
        return out;
    }
};

Status refuse(std::string message, const ConstraintSpec& spec) {
    return Status::error(StatusCode::InvalidArgument, std::move(message),
                         "hard constraint registry: constraint " + spec.tag());
}

}  // namespace

// ---- HardConstraint ----------------------------------------------------------------------------

bool HardConstraint::is_satisfied(const ProblemInstance& problem,
                                  const Schedule& schedule) const noexcept {
    return fits(problem, schedule) && check_schedule(problem, schedule);
}

bool HardConstraint::can_place(const ProblemInstance& problem, const Schedule& schedule,
                               const Placement& placement) const noexcept {
    return addable(problem, schedule, placement) && check_placement(problem, schedule, placement);
}

std::string HardConstraint::explain(const ProblemInstance& problem,
                                    const Schedule& schedule) const noexcept {
    std::string text = tag_ + " [" + std::string(constraint_type_name(type_)) + "]: " + rule();
    if (!fits(problem, schedule)) {
        return text + " Not checked: the schedule does not have this problem's days and scenes.";
    }
    const std::vector<std::string> found = breaches(problem, schedule);
    if (found.empty()) {
        return text + " Satisfied.";
    }
    text += " Violated: ";
    for (std::size_t i = 0; i < found.size(); ++i) {
        text += (i == 0 ? "" : "; ") + found[i];
    }
    return text + ".";
}

// ---- Factory and registry ----------------------------------------------------------------------

Result<std::unique_ptr<HardConstraint>> make_hard_constraint(const ConstraintSpec& spec) noexcept {
    if (!spec.is_hard()) {
        return refuse("a soft constraint is not a hard constraint", spec);
    }
    switch (spec.type()) {
        case ConstraintType::Availability: {
            const AvailabilityParams* params = spec.params_as<AvailabilityParams>();
            if (params != nullptr && params->kind == ResourceKind::Actor) {
                return std::unique_ptr<HardConstraint>(
                    std::make_unique<ActorAvailability>(spec.tag()));
            }
            if (params != nullptr && params->kind == ResourceKind::Location) {
                return std::unique_ptr<HardConstraint>(
                    std::make_unique<LocationAvailability>(spec.tag()));
            }
            return refuse("no availability data for this resource kind yet", spec);
        }
        case ConstraintType::ContractWindow:
            return std::unique_ptr<HardConstraint>(std::make_unique<ContractWindow>(spec.tag()));
        case ConstraintType::Dependencies:
            return std::unique_ptr<HardConstraint>(std::make_unique<Dependencies>(spec.tag()));
        case ConstraintType::DailyHourLimit:
            return std::unique_ptr<HardConstraint>(std::make_unique<DailyHourLimit>(spec.tag()));
        case ConstraintType::Turnaround:
            return std::unique_ptr<HardConstraint>(std::make_unique<Turnaround>(spec.tag()));
        case ConstraintType::DaylightWindow:
            return std::unique_ptr<HardConstraint>(
                std::make_unique<DaylightWindowRule>(spec.tag()));
        case ConstraintType::PermitRestrictions:
            return std::unique_ptr<HardConstraint>(
                std::make_unique<PermitRestrictionsRule>(spec.tag()));
        default:
            return refuse(std::string("no evaluator for hard constraint type ") +
                              std::string(constraint_type_name(spec.type())) + " yet",
                          spec);
    }
}

Result<HardConstraintRegistry> HardConstraintRegistry::from_constraints(
    const ConstraintSet& constraints) noexcept {
    HardConstraintRegistry registry;
    for (const ConstraintSpec& spec : constraints.constraints()) {
        if (!spec.is_hard()) {
            continue;
        }
        Result<std::unique_ptr<HardConstraint>> made = make_hard_constraint(spec);
        if (!made.ok()) {
            return made.status();
        }
        const Status added = registry.add(std::move(made).value());
        if (!added.ok()) {
            return added;
        }
    }
    return registry;
}

Status HardConstraintRegistry::add(std::unique_ptr<HardConstraint> constraint) noexcept {
    if (constraint == nullptr) {
        return Status::error(StatusCode::InvalidArgument, "hard constraint is null",
                             "hard constraint registry");
    }
    if (find(constraint->tag()) != nullptr) {
        return Status::error(StatusCode::AlreadyExists, "hard constraint tag is already registered",
                             "hard constraint registry: tag " + constraint->tag());
    }
    constraints_.push_back(std::move(constraint));
    return Status{};
}

const HardConstraint* HardConstraintRegistry::find(std::string_view tag) const noexcept {
    for (const auto& constraint : constraints_) {
        if (constraint->tag() == tag) {
            return constraint.get();
        }
    }
    return nullptr;
}

bool HardConstraintRegistry::is_satisfied(const ProblemInstance& problem,
                                          const Schedule& schedule) const noexcept {
    if (!fits(problem, schedule)) {
        return false;
    }
    for (const auto& constraint : constraints_) {
        if (!constraint->is_satisfied(problem, schedule)) {
            return false;
        }
    }
    return true;
}

bool HardConstraintRegistry::can_place(const ProblemInstance& problem, const Schedule& schedule,
                                       const Placement& placement) const noexcept {
    if (!addable(problem, schedule, placement)) {
        return false;
    }
    for (const auto& constraint : constraints_) {
        if (!constraint->can_place(problem, schedule, placement)) {
            return false;
        }
    }
    return true;
}

}  // namespace cuecut::engine
