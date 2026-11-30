#include "cuecut/engine/hard_constraint.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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
