#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/cost_evaluator.hpp"  // PenaltyTotal
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/time_model.hpp"

// Soft constraints: preferences scored as integer penalty points.
//
// Penalties are UNITLESS points (`PenaltyTotal`), never `Money`. They are returned and stored
// apart from the monetary breakdown and are never added to it. Anything that has a real price
// (overtime, company moves, hold days) is priced by `cost()` and is NOT scored here; in
// particular the idle-gap constraint ignores hold days.
//
// `evaluate` returns the RAW, unweighted penalty; weights are applied by `score_soft`
// (soft_profiles.hpp). Only PLACED scenes count, so a partial schedule can be evaluated.
// Deterministic, read-only, no randomness.
namespace cuecut::engine {

enum class SoftKind : std::uint8_t {
    ShootingDays = 0,    // 1 point per shooting day that has at least one scene
    LocationGrouping,    // 1 point per extra day a location is used beyond its first
    ActorIdleGaps,       // 1 point per started hour an actor waits between two calls on one day
    PreferredDates,      // 1 point per placed scene shot on a day outside its preferred days
    ScheduleDisruption,  // 1 point per scene placed on another day than in a baseline schedule
};

inline constexpr std::int32_t kSoftKindCount = 5;

// ---- Inputs that are not part of the schedule or the instance ----------------------------------

// The days one scene would like to be shot on. Days are project-relative (DayIdx), ranges are half
// open. An empty list states no preference: the scene never costs a point.
struct ScenePreferredDays {
    SceneIdx scene;
    std::vector<DayRange> days;
};

// The data source of `PreferredDates`: one entry per scene that has a preference, in any order. A
// scene without an entry has no preference. Not a `ConstraintParams` alternative: the soft kinds
// are built from a `SoftKind` alone (ADR 0020).
struct PreferredDatesParams {
    std::vector<ScenePreferredDays> scenes;
};

// What a kind may need besides the schedule and the instance. Both pointers are borrowed, optional
// and must outlive the call. A default `SoftContext` is "nothing given", and is what the
// two-argument `evaluate`, `describe` and `score_soft` pass.
//   preferred_dates  PreferredDates reads it; null means no scene has a preference (0 points).
//   baseline         ScheduleDisruption compares with it; null is InvalidArgument (a missing
//                    baseline is not "no disruption"). It must have the instance's scene and day
//                    counts.
struct SoftContext {
    const PreferredDatesParams* preferred_dates = nullptr;
    const Schedule* baseline = nullptr;
};

// Stable upper-snake name; "UNKNOWN" outside the enum.
[[nodiscard]] std::string_view soft_kind_name(SoftKind kind) noexcept;

// The hard/soft ConstraintType this kind corresponds to; nullopt for ShootingDays (the
// Technical Proposal 5.2 list has no type for it).
[[nodiscard]] std::optional<ConstraintType> soft_kind_constraint_type(SoftKind kind) noexcept;

class SoftConstraint {
public:
    virtual ~SoftConstraint() = default;

    [[nodiscard]] virtual SoftKind kind() const noexcept = 0;

    // Raw penalty of `schedule`, >= 0. InvalidArgument when the schedule has a different scene
    // or day count than the instance, or when the kind needs something `context` does not hold
    // (ScheduleDisruption without a baseline; PreferredDates with an unknown or repeated scene).
    [[nodiscard]] virtual Result<PenaltyTotal> evaluate(
        const Schedule& schedule, const ProblemInstance& instance,
        const SoftContext& context) const noexcept = 0;

    // The same with an empty context: the three original kinds are unchanged, PreferredDates is 0
    // and ScheduleDisruption is InvalidArgument.
    [[nodiscard]] Result<PenaltyTotal> evaluate(const Schedule& schedule,
                                                const ProblemInstance& instance) const noexcept {
        return evaluate(schedule, instance, SoftContext{});
    }

    // The violations in plain language, one per line, days numbered from 1. Empty when the
    // penalty is 0. When the schedule cannot be evaluated, the error text.
    [[nodiscard]] virtual std::string describe(const Schedule& schedule,
                                               const ProblemInstance& instance,
                                               const SoftContext& context) const noexcept = 0;

    [[nodiscard]] std::string describe(const Schedule& schedule,
                                       const ProblemInstance& instance) const noexcept {
        return describe(schedule, instance, SoftContext{});
    }
};

// The built-in constraint of this kind; nullptr for a value outside the enum.
[[nodiscard]] std::unique_ptr<SoftConstraint> make_soft_constraint(SoftKind kind) noexcept;

}  // namespace cuecut::engine
