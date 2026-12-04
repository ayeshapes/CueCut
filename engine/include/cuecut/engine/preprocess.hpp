#pragma once

#include <cstdint>
#include <vector>

#include "cuecut/engine/dynamic_bitset.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/lock_compiler.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/travel_matrix.hpp"

namespace cuecut::engine {

// What the generator needs before it starts, derived once from a problem, its travel matrix and
// its compiled locks (docs/specs/preprocessing.md). Read-only, so it can be shared between
// threads. Scenes are addressed by SceneIdx, as in ProblemInstance.
//
//   order               every scene, dependencies first (Kahn, smallest scene first among the
//                       scenes that can come next).
//   schedulable_days    per scene, day_count() bits: the days the scene can be shot on once the
//                       domain, calendar, contracts, location, permit dates, daylight and locks
//                       are all applied. Never empty in a built Preprocessed.
//   travel              the travel closure of the matrix given (shortest_path.hpp).
//   cluster             per scene, the id of its cluster: scenes linked, directly or through
//                       other scenes, by a shared location or a shared actor. Ids are
//                       0..cluster_count()-1, numbered by each cluster's smallest scene.
class Preprocessed {
public:
    [[nodiscard]] std::int32_t scene_count() const noexcept {
        return static_cast<std::int32_t>(schedulable_days_.size());
    }
    [[nodiscard]] const std::vector<SceneIdx>& order() const noexcept { return order_; }

    // Precondition: `scene` is 0..scene_count()-1; anything else terminates
    // (docs/specs/errors.md rule 6).
    [[nodiscard]] const DynamicBitset& schedulable_days(SceneIdx scene) const noexcept;
    [[nodiscard]] std::int32_t cluster(SceneIdx scene) const noexcept;

    [[nodiscard]] const TravelMatrix& travel() const noexcept { return travel_; }
    [[nodiscard]] std::int32_t cluster_count() const noexcept { return cluster_count_; }

private:
    friend Result<Preprocessed> preprocess(const ProblemInstance&, const TravelMatrix&,
                                           const CompiledLocks&) noexcept;

    Preprocessed(std::vector<SceneIdx> order, std::vector<DynamicBitset> schedulable_days,
                 TravelMatrix travel, std::vector<std::int32_t> cluster,
                 std::int32_t cluster_count);

    std::vector<SceneIdx> order_;
    std::vector<DynamicBitset> schedulable_days_;  // indexed by SceneIdx
    TravelMatrix travel_;
    std::vector<std::int32_t> cluster_;  // indexed by SceneIdx
    std::int32_t cluster_count_;
};

// Preprocesses `problem`. `travel` states the travel between its locations (the problem itself
// carries none); `locks` is the output of compile_locks (an empty CompiledLocks means no locks).
//
// A day is schedulable for a scene when ALL of these hold; they are applied in this order, and the
// order only decides which factor an Infeasible error names:
//   1. the problem's domain (scene date restrictions and actor availability);
//   2. the day fixed by a lock, when `locks.fixed` has one for the scene;
//   3. the calendar works that day;
//   4. every actor of the scene is within contract that day;
//   5. the scene's location is available that day;
//   6. the location's permit allows that day (an empty permit date list allows every day);
//   7. the scene fits inside that day's daylight, under its own and its location's daylight
//      rules (no rule, or no daylight data for the day: no narrowing).
//
// Errors, checked in this order, the first failing step returned:
//   1. InvalidArgument  `travel` is not over this problem's locations (other location count).
//   2. InvalidArgument  a pin names a scene or a day the problem does not have, or two fixed pins
//                       name one scene. A pin without a day is ignored.
//   3. InvalidArgument  the travel closure overflows (travel_closure).
//   4. Infeasible       the scene dependencies have a cycle (cannot happen for a built
//                       ProblemInstance).
//   5. Infeasible       one or more scenes have no schedulable day. The context names EVERY such
//                       scene by external id, in scene order, each with the factor that emptied it,
//                       e.g. "preprocess: S-1: calendar working days; S-3: daylight window".
//
// Deterministic: the same input gives the same output.
[[nodiscard]] Result<Preprocessed> preprocess(const ProblemInstance& problem,
                                              const TravelMatrix& travel,
                                              const CompiledLocks& locks) noexcept;

}  // namespace cuecut::engine
