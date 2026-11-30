#pragma once

#include <cstdint>
#include <vector>

#include "cuecut/engine/actor.hpp"
#include "cuecut/engine/dynamic_bitset.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/location.hpp"
#include "cuecut/engine/production_calendar.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/scene.hpp"

namespace cuecut::engine {

// One validated scheduling problem: its scenes, actors, locations, calendar and
// horizon, plus the feasible-day domain of every scene. Read-only once built, so
// it can be shared between threads.
//
// Position in a vector is the entity's index: scenes()[i] is SceneIdx{i}, and
// every reference inside a scene is such an index.
//
// A day is in a scene's domain when it is 0..day_count-1, the scene's
// DateRestrictions allow it AND every actor of the scene is available
// (Actor::is_available). Nothing else narrows a domain: the calendar's working
// days, actor contracts and location availability and permits are NOT applied,
// so a day in a domain is not necessarily schedulable
// (docs/specs/problem-instance.md).
//
// Every built instance has a non-empty domain for every scene.
class ProblemInstance {
public:
    struct Spec {
        std::vector<Scene> scenes;
        std::vector<Actor> actors;
        std::vector<Location> locations;
        ProductionCalendar calendar;
        std::int32_t day_count = 0;  // the horizon: days 0..day_count-1
    };

    // Checks run in this order and the first failing step is returned:
    //   1. InvalidArgument: day_count is negative.
    //   2. Scene by scene: InvalidArgument when Scene::validate() fails;
    //      NotFound for a location, actor or dependency index that does not
    //      exist; InvalidArgument for a scene that depends on itself.
    //   3. Infeasible: the dependencies form a cycle; the context names one.
    //   4. Infeasible: one or more scenes have no feasible day; the context
    //      names ALL of them, in scene order.
    [[nodiscard]] static Result<ProblemInstance> create(Spec spec) noexcept;

    [[nodiscard]] std::int32_t day_count() const noexcept { return day_count_; }
    [[nodiscard]] std::int32_t scene_count() const noexcept {
        return static_cast<std::int32_t>(scenes_.size());
    }
    [[nodiscard]] const std::vector<Scene>& scenes() const noexcept { return scenes_; }
    [[nodiscard]] const std::vector<Actor>& actors() const noexcept { return actors_; }
    [[nodiscard]] const std::vector<Location>& locations() const noexcept { return locations_; }
    [[nodiscard]] const ProductionCalendar& calendar() const noexcept { return calendar_; }

    // The feasible days of a scene: day_count() bits, bit d = day d. Precondition:
    // `scene` is 0..scene_count()-1; anything else terminates (docs/specs/errors.md
    // rule 6).
    [[nodiscard]] const DynamicBitset& domain(SceneIdx scene) const noexcept;

private:
    ProblemInstance(Spec spec, std::vector<DynamicBitset> domains);

    std::vector<Scene> scenes_;
    std::vector<Actor> actors_;
    std::vector<Location> locations_;
    ProductionCalendar calendar_;
    std::int32_t day_count_;
    std::vector<DynamicBitset> domains_;  // indexed by SceneIdx
};

}  // namespace cuecut::engine
