#include "cuecut/engine/preprocess.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/graph.hpp"
#include "cuecut/engine/shortest_path.hpp"
#include "cuecut/engine/status.hpp"

namespace cuecut::engine {

namespace {

// An Infeasible context names at most this many scenes, like Graph::topological_sort.
constexpr std::size_t kMaxNamedScenes = 20;

// The mask of the days 0..day_count-1 for which `holds(DayIdx)` is true.
template <typename Holds>
DynamicBitset make_mask(std::int32_t day_count, Holds holds) {
    DynamicBitset mask(static_cast<std::size_t>(day_count));
    for (std::int32_t day = 0; day < day_count; ++day) {
        if (holds(DayIdx{day})) {
            mask.set(static_cast<std::size_t>(day));
        }
    }
    return mask;
}

// The masks every scene is narrowed by, computed once per actor, location and calendar.
struct Masks {
    DynamicBitset working;                 // the calendar works the day
    std::vector<DynamicBitset> contract;   // per actor: the day is within contract
    std::vector<DynamicBitset> available;  // per location: available that day
    std::vector<DynamicBitset> permitted;  // per location: the permit allows the day
};

Masks build_masks(const ProblemInstance& problem) {
    const std::int32_t day_count = problem.day_count();
    Masks masks;
    masks.working = make_mask(
        day_count, [&problem](DayIdx day) { return problem.calendar().is_working_day(day); });
    for (const Actor& actor : problem.actors()) {
        masks.contract.push_back(
            make_mask(day_count, [&actor](DayIdx day) { return actor.is_within_contract(day); }));
    }
    for (const Location& location : problem.locations()) {
        masks.available.push_back(
            make_mask(day_count, [&location](DayIdx day) { return location.is_available(day); }));
        const std::vector<DayRange>& dates = location.permit().permitted_dates;
        masks.permitted.push_back(make_mask(
            day_count, [&dates](DayIdx day) { return dates.empty() || contains_day(dates, day); }));
    }
    return masks;
}

// True when `scene` can be shot inside the daylight of `day` under its own rule and its
// location's rule. True when neither has a rule or the calendar has no daylight for the day: only
// a day PROVED too short is excluded.
bool fits_daylight(const ProductionCalendar& calendar, DayIdx day, const Scene& scene,
                   const Location& location) {
    const std::optional<Interval> light = calendar.daylight_for_day(day);
    if (!light.has_value()) {
        return true;
    }
    const std::int64_t sunrise = light->start().value();
    const std::int64_t sunset = light->end().value();
    std::int64_t start = sunrise;
    std::int64_t end = sunset;
    for (const std::optional<DaylightWindow>& rule : {scene.daylight, location.daylight()}) {
        if (rule.has_value()) {
            start = std::max(start, sunrise + rule->minutes_after_sunrise);
            end = std::min(end, sunset - rule->minutes_before_sunset);
        }
    }
    return end - start >= scene.duration_minutes;
}

std::string lock_text(const ScenePin& pin) {
    std::string text = "locked day " + std::to_string(pin.day->value());
    if (!pin.day_tag.empty()) {
        text += " (lock '" + pin.day_tag + "')";
    }
    return text;
}

// Narrows `scene`'s days factor by factor, in the fixed order of preprocess.hpp. Returns the days
// left, or the reason the first emptying factor gives.
struct Narrowed {
    DynamicBitset days;
    std::string reason;  // empty when `days` is not empty
};

Narrowed narrow_scene(const ProblemInstance& problem, const Masks& masks, SceneIdx index,
                      const ScenePin* pin) {
    const Scene& scene = problem.scenes()[index.index()];
    const Location& location = problem.locations()[scene.location.index()];
    DynamicBitset days = problem.domain(index);

    // A factor that empties the days: for a locked scene the lock is named too, because the
    // locked day is the only one left by then and this factor is what removes it.
    const auto emptied_by = [&days, pin](const std::string& factor) {
        return Narrowed{days,
                        pin == nullptr ? factor : lock_text(*pin) + " is excluded by " + factor};
    };

    if (pin != nullptr) {
        DynamicBitset only(days.size());
        only.set(static_cast<std::size_t>(pin->day->value()));
        days &= only;
        if (days.none()) {
            return Narrowed{days, lock_text(*pin) +
                                      " is not in the domain (date restrictions or actor "
                                      "availability)"};
        }
    }
    days &= masks.working;
    if (days.none()) {
        return emptied_by("calendar working days");
    }
    for (const ActorIdx actor : scene.actors) {
        days &= masks.contract[actor.index()];
        if (days.none()) {
            return emptied_by("contract window of actor " +
                              problem.actors()[actor.index()].external_id());
        }
    }
    days &= masks.available[scene.location.index()];
    if (days.none()) {
        return emptied_by("availability of location " + location.external_id());
    }
    days &= masks.permitted[scene.location.index()];
    if (days.none()) {
        return emptied_by("permit dates of location " + location.external_id());
    }
    if (scene.daylight.has_value() || location.daylight().has_value()) {
        DynamicBitset fits(days.size());
        days.for_each_set_bit([&](std::size_t day) {
            if (fits_daylight(problem.calendar(), DayIdx{static_cast<std::int32_t>(day)}, scene,
                              location)) {
                fits.set(day);
            }
        });
        days &= fits;
        if (days.none()) {
            return emptied_by("daylight window");
        }
    }
    return Narrowed{std::move(days), ""};
}

// Checks the pins and returns the fixed pin of every scene (nullptr: none).
Result<std::vector<const ScenePin*>> pins_by_scene(const ProblemInstance& problem,
                                                   const CompiledLocks& locks) {
    std::vector<const ScenePin*> by_scene(problem.scenes().size(), nullptr);
    for (const ScenePin& pin : locks.fixed) {
        if (!pin.scene.valid() || pin.scene.index() >= by_scene.size()) {
            return Status::error(StatusCode::InvalidArgument,
                                 "a lock pins a scene the problem does not have",
                                 "preprocess: scene index " + std::to_string(pin.scene.value()));
        }
        if (!pin.day.has_value()) {
            continue;  // a pin without a day fixes nothing
        }
        if (!pin.day->valid() || pin.day->value() >= problem.day_count()) {
            return Status::error(
                StatusCode::InvalidArgument, "a lock fixes a day outside the horizon",
                "preprocess: scene " + problem.scenes()[pin.scene.index()].external_id + ", day " +
                    std::to_string(pin.day->value()));
        }
        if (by_scene[pin.scene.index()] != nullptr) {
            return Status::error(
                StatusCode::InvalidArgument, "two fixed pins name one scene",
                "preprocess: scene " + problem.scenes()[pin.scene.index()].external_id);
        }
        by_scene[pin.scene.index()] = &pin;
    }
    return by_scene;
}

Result<std::vector<SceneIdx>> dependency_order(const ProblemInstance& problem) {
    Result<Graph> graph = Graph::create(problem.scene_count());
    if (!graph.ok()) {
        return graph.status();
    }
    for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
        for (const SceneIdx dependency :
             problem.scenes()[static_cast<std::size_t>(i)].dependencies) {
            if (const Status added = graph.value().add_edge(dependency.value(), i); !added.ok()) {
                return added;
            }
        }
    }
    const Result<std::vector<Graph::Node>> sorted = graph.value().topological_sort();
    if (!sorted.ok()) {
        return sorted.status();
    }
    std::vector<SceneIdx> order;
    order.reserve(sorted.value().size());
    for (const Graph::Node node : sorted.value()) {
        order.emplace_back(node);
    }
    return order;
}

struct Clusters {
    std::vector<std::int32_t> of_scene;
    std::int32_t count = 0;
};

// Connected components of "shares a location or an actor", found with BFS on an undirected Graph.
// Scenes that share a location (or an actor) are chained in scene order, which links the same
// scenes as a clique would with far fewer edges. Components are numbered by their smallest scene.
Result<Clusters> cluster_scenes(const ProblemInstance& problem) {
    Result<Graph> built = Graph::create(problem.scene_count());
    if (!built.ok()) {
        return built.status();
    }
    Graph& graph = built.value();

    std::vector<std::vector<Graph::Node>> by_location(problem.locations().size());
    std::vector<std::vector<Graph::Node>> by_actor(problem.actors().size());
    for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
        const Scene& scene = problem.scenes()[static_cast<std::size_t>(i)];
        by_location[scene.location.index()].push_back(i);
        for (const ActorIdx actor : scene.actors) {
            by_actor[actor.index()].push_back(i);
        }
    }
    for (const auto* groups : {&by_location, &by_actor}) {
        for (const std::vector<Graph::Node>& group : *groups) {
            for (std::size_t k = 1; k < group.size(); ++k) {
                if (const Status s = graph.add_edge(group[k - 1], group[k]); !s.ok()) {
                    return s;
                }
                if (const Status s = graph.add_edge(group[k], group[k - 1]); !s.ok()) {
                    return s;
                }
            }
        }
    }

    Clusters clusters;
    clusters.of_scene.assign(problem.scenes().size(), -1);
    for (std::int32_t start = 0; start < problem.scene_count(); ++start) {
        if (clusters.of_scene[static_cast<std::size_t>(start)] >= 0) {
            continue;
        }
        const Result<std::vector<Graph::Node>> visited = graph.bfs(start);
        if (!visited.ok()) {
            return visited.status();
        }
        for (const Graph::Node node : visited.value()) {
            clusters.of_scene[static_cast<std::size_t>(node)] = clusters.count;
        }
        ++clusters.count;
    }
    return clusters;
}

}  // namespace

Preprocessed::Preprocessed(std::vector<SceneIdx> order, std::vector<DynamicBitset> schedulable_days,
                           TravelMatrix travel, std::vector<std::int32_t> cluster,
                           std::int32_t cluster_count)
    : order_(std::move(order)),
      schedulable_days_(std::move(schedulable_days)),
      travel_(std::move(travel)),
      cluster_(std::move(cluster)),
      cluster_count_(cluster_count) {}

const DynamicBitset& Preprocessed::schedulable_days(SceneIdx scene) const noexcept {
    if (!scene.valid() || scene.index() >= schedulable_days_.size()) {
        std::terminate();
    }
    return schedulable_days_[scene.index()];
}

std::int32_t Preprocessed::cluster(SceneIdx scene) const noexcept {
    if (!scene.valid() || scene.index() >= cluster_.size()) {
        std::terminate();
    }
    return cluster_[scene.index()];
}

Result<Preprocessed> preprocess(const ProblemInstance& problem, const TravelMatrix& travel,
                                const CompiledLocks& locks) noexcept {
    if (travel.location_count() != static_cast<std::int32_t>(problem.locations().size())) {
        return Status::error(
            StatusCode::InvalidArgument, "the travel matrix is not over the problem's locations",
            "preprocess: matrix has " + std::to_string(travel.location_count()) +
                " locations, problem has " + std::to_string(problem.locations().size()));
    }
    const Result<std::vector<const ScenePin*>> pins = pins_by_scene(problem, locks);
    if (!pins.ok()) {
        return pins.status();
    }
    Result<TravelMatrix> closure = travel_closure(travel);
    if (!closure.ok()) {
        return closure.status();
    }
    Result<std::vector<SceneIdx>> order = dependency_order(problem);
    if (!order.ok()) {
        return order.status();
    }

    const Masks masks = build_masks(problem);
    std::vector<DynamicBitset> schedulable;
    schedulable.reserve(problem.scenes().size());
    std::vector<std::string> failures;  // "S-3: reason", in scene order
    for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
        const SceneIdx index{i};
        Narrowed narrowed = narrow_scene(problem, masks, index, pins.value()[index.index()]);
        if (!narrowed.reason.empty()) {
            failures.push_back(problem.scenes()[index.index()].external_id + ": " +
                               narrowed.reason);
        }
        schedulable.push_back(std::move(narrowed.days));
    }
    if (!failures.empty()) {
        std::string context = "preprocess: ";
        const std::size_t named = std::min(failures.size(), kMaxNamedScenes);
        for (std::size_t k = 0; k < named; ++k) {
            context += (k == 0 ? "" : "; ") + failures[k];
        }
        if (failures.size() > named) {
            context += " (+" + std::to_string(failures.size() - named) + " more)";
        }
        return Status::error(StatusCode::Infeasible, "scene has no schedulable day",
                             std::move(context));
    }

    Result<Clusters> clusters = cluster_scenes(problem);
    if (!clusters.ok()) {
        return clusters.status();
    }
    return Preprocessed(std::move(order).value(), std::move(schedulable),
                        std::move(closure).value(), std::move(clusters.value().of_scene),
                        clusters.value().count);
}

}  // namespace cuecut::engine
