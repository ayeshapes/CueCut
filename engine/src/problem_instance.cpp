#include "cuecut/engine/problem_instance.hpp"

#include <cstddef>
#include <exception>
#include <string>
#include <utility>

#include "cuecut/engine/graph.hpp"

namespace cuecut::engine {

namespace {

Status problem_error(StatusCode code, std::string message, const std::string& detail) {
    return Status::error(code, std::move(message), "problem instance: " + detail);
}

template <typename IdxT>
bool exists(IdxT idx, std::size_t count) noexcept {
    return idx.valid() && idx.index() < count;
}

Status unknown_reference(const Scene& scene, const char* kind, std::int32_t value) {
    return problem_error(StatusCode::NotFound, std::string("scene refers to an unknown ") + kind,
                         "scene " + scene.external_id + ": " + kind + "=" + std::to_string(value));
}

Status check_references(const ProblemInstance::Spec& spec, SceneIdx self) {
    const Scene& scene = spec.scenes[self.index()];
    if (!exists(scene.location, spec.locations.size())) {
        return unknown_reference(scene, "location", scene.location.value());
    }
    for (const ActorIdx actor : scene.actors) {
        if (!exists(actor, spec.actors.size())) {
            return unknown_reference(scene, "actor", actor.value());
        }
    }
    for (const SceneIdx dependency : scene.dependencies) {
        if (!exists(dependency, spec.scenes.size())) {
            return unknown_reference(scene, "dependency", dependency.value());
        }
        if (dependency == self) {
            return problem_error(StatusCode::InvalidArgument, "scene must not depend on itself",
                                 "scene " + scene.external_id +
                                     ": dependency=" + std::to_string(dependency.value()));
        }
    }
    return Status{};
}

Status check_scenes(const ProblemInstance::Spec& spec) {
    for (std::size_t i = 0; i < spec.scenes.size(); ++i) {
        if (Status status = spec.scenes[i].validate(); !status.ok()) {
            return status;
        }
        const SceneIdx self{static_cast<std::int32_t>(i)};
        if (Status status = check_references(spec, self); !status.ok()) {
            return status;
        }
    }
    return Status{};
}

// Precondition: check_scenes passed, so every dependency is an existing scene.
Status check_acyclic(const std::vector<Scene>& scenes) {
    Result<Graph> graph = Graph::create(static_cast<Graph::Node>(scenes.size()));
    if (!graph.ok()) {
        return graph.status();
    }
    // Edges run in shooting order: from the scene to shoot first to its dependent.
    for (std::size_t i = 0; i < scenes.size(); ++i) {
        for (const SceneIdx dependency : scenes[i].dependencies) {
            const Status added =
                graph.value().add_edge(dependency.value(), static_cast<Graph::Node>(i));
            if (!added.ok()) {
                return added;
            }
        }
    }
    const CycleReport report = graph.value().find_cycles();
    if (report.acyclic()) {
        return Status{};
    }
    std::string cycle;
    for (const Graph::Node node : report.cycle) {
        cycle += scenes[static_cast<std::size_t>(node)].external_id + " -> ";
    }
    cycle += scenes[static_cast<std::size_t>(report.cycle.front())].external_id;
    return problem_error(StatusCode::Infeasible, "scene dependencies form a cycle",
                         "cycle " + cycle);
}

// For each actor, the days of the horizon on which the actor is available.
std::vector<DynamicBitset> actor_days(const std::vector<Actor>& actors, std::int32_t day_count) {
    std::vector<DynamicBitset> result;
    result.reserve(actors.size());
    for (const Actor& actor : actors) {
        DynamicBitset days(static_cast<std::size_t>(day_count));
        for (std::int32_t day = 0; day < day_count; ++day) {
            if (actor.is_available(DayIdx{day})) {
                days.set(static_cast<std::size_t>(day));
            }
        }
        result.push_back(std::move(days));
    }
    return result;
}

// Precondition: check_scenes passed.
std::vector<DynamicBitset> scene_domains(const ProblemInstance::Spec& spec) {
    const std::vector<DynamicBitset> available = actor_days(spec.actors, spec.day_count);
    std::vector<DynamicBitset> domains;
    domains.reserve(spec.scenes.size());
    for (const Scene& scene : spec.scenes) {
        DynamicBitset domain(static_cast<std::size_t>(spec.day_count));
        for (std::int32_t day = 0; day < spec.day_count; ++day) {
            if (scene.date_restrictions.allows(DayIdx{day})) {
                domain.set(static_cast<std::size_t>(day));
            }
        }
        for (const ActorIdx actor : scene.actors) {
            domain &= available[actor.index()];
        }
        domains.push_back(std::move(domain));
    }
    return domains;
}

Status check_domains(const std::vector<Scene>& scenes, const std::vector<DynamicBitset>& domains) {
    std::string empty;
    for (std::size_t i = 0; i < domains.size(); ++i) {
        if (domains[i].none()) {
            empty += (empty.empty() ? "" : ", ") + scenes[i].external_id;
        }
    }
    if (empty.empty()) {
        return Status{};
    }
    return problem_error(StatusCode::Infeasible, "scene has no feasible day", "scenes " + empty);
}

}  // namespace

ProblemInstance::ProblemInstance(Spec spec, std::vector<DynamicBitset> domains)
    : scenes_(std::move(spec.scenes)),
      actors_(std::move(spec.actors)),
      locations_(std::move(spec.locations)),
      calendar_(std::move(spec.calendar)),
      day_count_(spec.day_count),
      domains_(std::move(domains)) {}

Result<ProblemInstance> ProblemInstance::create(Spec spec) noexcept {
    if (spec.day_count < 0) {
        return problem_error(StatusCode::InvalidArgument, "day count must not be negative",
                             "day_count=" + std::to_string(spec.day_count));
    }
    if (Status status = check_scenes(spec); !status.ok()) {
        return status;
    }
    if (Status status = check_acyclic(spec.scenes); !status.ok()) {
        return status;
    }
    std::vector<DynamicBitset> domains = scene_domains(spec);
    if (Status status = check_domains(spec.scenes, domains); !status.ok()) {
        return status;
    }
    return ProblemInstance{std::move(spec), std::move(domains)};
}

const DynamicBitset& ProblemInstance::domain(SceneIdx scene) const noexcept {
    if (!exists(scene, domains_.size())) {
        std::terminate();
    }
    return domains_[scene.index()];
}

}  // namespace cuecut::engine
