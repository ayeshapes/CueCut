#include "cuecut/validator/validator.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/actor.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/location.hpp"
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
    DependencyOrder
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
                case Rule::DependencyOrder:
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
        } else {
            check_scene_day_rule(rule, problem, schedule, spec->tag(), out);
        }
    }
    return out;
}

}  // namespace cuecut::validator
