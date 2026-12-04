#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/lock.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

// What the locks of a problem say about one scene: where it must be, when, and at which place in
// its day. Every field is optional; the tag of the lock that set a field travels with it so a
// conflict or a breach can name the lock (docs/specs/lock-compiler.md).
struct ScenePin {
    SceneIdx scene;
    std::optional<DayIdx> day;                // the scene is shot on this day
    std::optional<Interval> window;           // its slot lies inside this window (one day)
    std::optional<std::int32_t> position;     // 0-based position among its day's slots
    std::string day_tag;                      // lock that set `day`, empty when `day` is not set
    std::string window_tag;                   // likewise for `window`
    std::string position_tag;                 // likewise for `position`
};

// A rule that is about a day or an actor, not about one scene. The scene-level part of a lock
// (the day a listed scene is fixed to) is in `fixed`; these are what is left.
enum class ExtraKind : std::uint8_t {
    DayOnly = 0,  // day `day` holds only the scenes in `scenes` (empty: no shooting that day)
    DayLocation,  // every scene shot on day `day` is at `location`
    ActorWorks,   // actor `actor` works on day `day`
};

struct ExtraRule {
    ExtraKind kind = ExtraKind::DayOnly;
    DayIdx day;
    std::vector<SceneIdx> scenes;  // DayOnly: sorted, no duplicates
    LocationIdx location;          // DayLocation
    ActorIdx actor;                // ActorWorks
    std::string tag;               // the lock this rule comes from
};

// The result of compiling a problem's locks, before any search starts.
//
//   fixed          pins whose day is known, one per scene, sorted by scene index. These scenes
//                  are not decision variables any more: their day is given.
//   open           pins that have a window or a position but no day (a Time or Sequence lock on a
//                  scene nothing else fixes), one per scene, sorted by scene index. The scene is
//                  still a decision variable; the pin narrows where it may go.
//   locked_scenes  the scenes of `fixed`, sorted: the scenes removed from the decision variables.
//   extra          day and actor rules, in the order the locks were given.
struct CompiledLocks {
    std::vector<ScenePin> fixed;
    std::vector<ScenePin> open;
    std::vector<SceneIdx> locked_scenes;
    std::vector<ExtraRule> extra;

    [[nodiscard]] bool is_locked(SceneIdx scene) const noexcept;
    // No lock at all: the FixedDateAndLocks constraint then holds for every schedule.
    [[nodiscard]] bool empty() const noexcept {
        return fixed.empty() && open.empty() && extra.empty();
    }
};

// Compiles `locks` for `problem`. `baseline` is the schedule a Schedule lock refers to; it may be
// null when no lock is of that kind. Deterministic: locks are read in the order given.
//
//   InvalidArgument  two locks share a tag; a lock names a day outside 0..day_count-1; a Schedule
//                    lock needs a baseline and there is none, or the baseline is not this
//                    problem's (other day or scene count), or it freezes more days than the
//                    problem has.
//   NotFound         a lock names a scene, location or actor the problem does not have.
//   Infeasible       the locks cannot all hold. The message says what clashes, and the context
//                    names the locks involved by tag (both, when two locks clash):
//                      - two locks fix one scene to two days;
//                      - a Day lock excludes a scene that another lock fixes to that day, or two
//                        Day locks list different scenes for one day;
//                      - a Location lock clashes with a scene fixed to its day, or with another
//                        Location lock on the same day;
//                      - two Time locks on one scene have no common minute; two Sequence locks
//                        on one scene name different positions; two scenes are fixed to one
//                        position of one day, or a position is past the end of a Day lock;
//                      - a fixed day is not in the scene's feasible domain;
//                      - an Actor lock cannot be met: no scene of the actor can be shot that day.
//                    Nothing is resolved silently.
[[nodiscard]] Result<CompiledLocks> compile_locks(const ProblemInstance& problem,
                                                  const std::vector<LockSpec>& locks,
                                                  const Schedule* baseline = nullptr) noexcept;

// Sets Slot::locked on the slot of every scene in `compiled.locked_scenes` that `schedule` has
// placed, keeping its day, position and times. Schedules the engine produces go through this so
// a locked slot stays marked (docs/specs/lock-compiler.md). InvalidArgument when the schedule is
// not this compiled set's problem's (a scene index out of range).
[[nodiscard]] Status mark_locked_slots(const CompiledLocks& compiled, Schedule& schedule) noexcept;

}  // namespace cuecut::engine
