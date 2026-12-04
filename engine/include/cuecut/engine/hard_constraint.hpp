#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"

namespace cuecut::engine {

// A scene about to be added to a schedule: the day, the position among that day's slots as
// Schedule::add_scene takes it (0..slots in the day), and the slot itself (scene and times).
struct Placement {
    DayIdx day;
    std::int32_t position = 0;
    Slot slot;
};

// How one hard constraint (a ConstraintSpec of a 5.1 type) is checked against a schedule
// (docs/specs/constraints.md, ADR 0007). Three questions:
//
//   is_satisfied  does the whole schedule respect the rule?
//   can_place     if the schedule respects it now, would it still after adding this placement?
//   explain       the rule in words and, for this schedule, why it holds or what breaks it.
//
// A schedule is judged by what it contains. A scene that is not placed breaks no rule; whether
// every scene is placed is for the validator.
//
// can_place(S, p) is true exactly when is_satisfied(S + p) is, PROVIDED is_satisfied(S) is true;
// that agreement is what lets a solver test a move without rebuilding the schedule. If S already
// breaks the rule, can_place says nothing useful.
//
// Strict by construction: a schedule that is not this problem's (other day or scene count) is
// never satisfied, and a placement Schedule::add_scene would refuse can never be placed. The
// checks are non-virtual and run before the constraint's own, so a new constraint cannot skip
// them. Every constraint carries the unique tag of its ConstraintSpec.
//
// Evaluators are stateless and read-only; they may be shared between threads.
class HardConstraint {
public:
    virtual ~HardConstraint() = default;
    HardConstraint(const HardConstraint&) = delete;
    HardConstraint& operator=(const HardConstraint&) = delete;

    [[nodiscard]] const std::string& tag() const noexcept { return tag_; }
    [[nodiscard]] ConstraintType type() const noexcept { return type_; }

    [[nodiscard]] bool is_satisfied(const ProblemInstance& problem,
                                    const Schedule& schedule) const noexcept;
    [[nodiscard]] bool can_place(const ProblemInstance& problem, const Schedule& schedule,
                                 const Placement& placement) const noexcept;

    // Never empty: "<tag> [TYPE]: <rule>" then "Satisfied." or "Violated: <each breach>", scenes
    // by external id and days by day index. A schedule that is not this problem's is reported as
    // not checked.
    [[nodiscard]] std::string explain(const ProblemInstance& problem,
                                      const Schedule& schedule) const noexcept;

protected:
    HardConstraint(ConstraintType type, std::string tag) : type_(type), tag_(std::move(tag)) {}

private:
    // Called only with a schedule that fits the problem (and, for check_placement, a placement
    // that the schedule can take).
    [[nodiscard]] virtual bool check_schedule(const ProblemInstance& problem,
                                              const Schedule& schedule) const noexcept = 0;
    [[nodiscard]] virtual bool check_placement(const ProblemInstance& problem,
                                               const Schedule& schedule,
                                               const Placement& placement) const noexcept = 0;
    [[nodiscard]] virtual std::string rule() const = 0;  // one sentence, not empty
    [[nodiscard]] virtual std::vector<std::string> breaches(const ProblemInstance& problem,
                                                            const Schedule& schedule) const = 0;

    ConstraintType type_;
    std::string tag_;
};

// The evaluator for a hard spec. InvalidArgument, with the tag as context, when the spec is soft
// or when no evaluator exists for it yet: a hard constraint that cannot be checked is an error,
// never a constraint that is quietly left out. Evaluators exist for:
//
//   Availability (Actor and Location kinds), ContractWindow, Dependencies, DailyHourLimit,
//   Turnaround, DaylightWindow, PermitRestrictions
//
// The other hard types (and Availability of Crew or Equipment) have none yet.
[[nodiscard]] Result<std::unique_ptr<HardConstraint>> make_hard_constraint(
    const ConstraintSpec& spec) noexcept;

// Evaluators in registration order, with unique tags.
class HardConstraintRegistry {
public:
    // One evaluator per HARD spec of `constraints`, in set order; soft specs are skipped. The
    // first spec make_hard_constraint refuses is the error.
    [[nodiscard]] static Result<HardConstraintRegistry> from_constraints(
        const ConstraintSet& constraints) noexcept;

    // InvalidArgument for a null pointer; AlreadyExists when the tag is taken (unchanged).
    [[nodiscard]] Status add(std::unique_ptr<HardConstraint> constraint) noexcept;

    // The constraint with this tag, or nullptr.
    [[nodiscard]] const HardConstraint* find(std::string_view tag) const noexcept;

    [[nodiscard]] const std::vector<std::unique_ptr<HardConstraint>>& constraints() const noexcept {
        return constraints_;
    }
    [[nodiscard]] std::size_t size() const noexcept { return constraints_.size(); }

    // The schedule is this problem's and every constraint holds. An empty registry holds for any
    // schedule that is this problem's.
    [[nodiscard]] bool is_satisfied(const ProblemInstance& problem,
                                    const Schedule& schedule) const noexcept;
    // The schedule could take the placement and every constraint allows it (the precondition of
    // HardConstraint::can_place applies).
    [[nodiscard]] bool can_place(const ProblemInstance& problem, const Schedule& schedule,
                                 const Placement& placement) const noexcept;

private:
    std::vector<std::unique_ptr<HardConstraint>> constraints_;
};

}  // namespace cuecut::engine
