#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/cost_evaluator.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/payment_rule.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/schedule_move.hpp"
#include "cuecut/engine/soft_constraint.hpp"
#include "cuecut/engine/soft_profiles.hpp"
#include "cuecut/engine/time_model.hpp"

// Delta evaluation (docs/specs/delta-evaluation.md): the cost and soft-penalty change of a `Move`
// without pricing the whole schedule again. This is the performance core of every optimizer.
//
// A `DeltaEvaluator` is built from a COMPLETE schedule and keeps what it needs to price a move
// cheaply:
//   - per day: the location fees, company moves and overtime of the day, the soft points of the
//     day, and the locations it uses;
//   - per actor: the days they work with their scene times, and their pay, hold and pickup
//     amounts (the hold and drop-and-pickup program is per actor, so only the actors a move
//     touches are priced again);
//   - per location: the number of days it is used (for `LocationGrouping`);
//   - the running totals of every cost component and of the soft score.
//
//   evaluate(move)  the change by cost component and in soft points; nothing observable changes.
//   commit(move)    the same, and the move is applied.
//   undo()          takes back the last commit exactly (schedule, caches and totals).
//
// The delta of a move is `cost(schedule after) - cost(schedule before)` for every component and
// `score_soft(after) - score_soft(before)` for the soft total, exactly: the tests prove it on
// thousands of seeded random moves.
//
// Legality is NOT checked here, as in schedule_move.hpp: a move that breaks availability, a lock,
// time order or an overlap is priced like any other (the caller asks the validator). The one
// exception is what `cost` itself refuses: a move that leaves a day beyond the calendar's
// overtime limit, or on a day the calendar does not work, returns the same error `cost` would
// (`ConstraintViolation`), because a hard limit of the calendar is never priced away
// (ADR 0016).
//
// Everything is integer: money is `Money` (minor units), points are int64. An overflow of an
// amount, a total or a weighted soft value is `InvalidArgument`; nothing is wrapped or clamped.
//
// Not thread-safe: `evaluate` applies the move to the evaluator's own copy of the schedule and
// takes it back, so even a "read" needs exclusive access. One evaluator per thread (copying one
// is allowed and gives an independent evaluator).
namespace cuecut::engine {

// What a move changes in the soft score, for the kinds the weights apply.
struct SoftDeltaLine {
    SoftKind kind = SoftKind::ShootingDays;
    std::int64_t raw_delta = 0;       // change of the unweighted points
    std::int32_t weight = 0;          // the profile's weight
    std::int64_t weighted_delta = 0;  // change of the weighted points (raw_delta * weight)

    friend constexpr bool operator==(const SoftDeltaLine&, const SoftDeltaLine&) noexcept = default;
};

// The change of the soft score: one line per kind with a weight above 0, in `SoftKind` order, and
// their sum. Unitless points, signed, never money.
struct SoftDelta {
    std::vector<SoftDeltaLine> lines;
    // `total.points` is the change of the weighted total (it may be negative).
    PenaltyTotal total;

    friend bool operator==(const SoftDelta&, const SoftDelta&) noexcept = default;
};

// The change of a move: money by component, and the soft change, kept apart.
struct Delta {
    // Indexed by `static_cast<std::size_t>(CostComponent)`: after - before, all in the profile's
    // currency, in the order of `kCostComponents`. May be negative. Use `Delta::of`.
    std::array<Money, kCostComponents.size()> cost;
    // The sum of the six components (after - before).
    Money total;
    SoftDelta soft;

    // A delta of zero in `currency` (`Money` has no default value: it always has a currency).
    explicit Delta(const Currency& currency) noexcept
        : cost{Money::zero(currency), Money::zero(currency), Money::zero(currency),
               Money::zero(currency), Money::zero(currency), Money::zero(currency)},
          total(Money::zero(currency)) {}

    [[nodiscard]] const Money& of(CostComponent component) const noexcept {
        return cost[static_cast<std::size_t>(component)];
    }

    friend bool operator==(const Delta&, const Delta&) noexcept = default;
};

class DeltaEvaluator {
public:
    // Builds the caches from `initial`, which must be a complete schedule for `problem`.
    //
    // The schedule is priced once with `cost` and scored once with `score_soft`, so every error
    // of those is returned here unchanged (an incomplete schedule or a day past the calendar's
    // limit is `ConstraintViolation`, a schedule for another instance, a pricing problem or an
    // invalid weight is whatever `cost` / `score_soft` report). Then the caches are checked
    // against that full result, component by component and kind by kind; a difference is
    // `Internal` (a bug here, never a user error).
    //
    // `problem`, `constraints`, `profile` and the pointers inside `context` are borrowed and must
    // outlive the evaluator; `weights` is copied. Soft kinds with weight 0 are not tracked.
    [[nodiscard]] static Result<DeltaEvaluator> create(const ProblemInstance& problem,
                                                       const ConstraintSet& constraints,
                                                       const CostProfile& profile,
                                                       const SoftWeights& weights,
                                                       const SoftContext& context,
                                                       Schedule initial) noexcept;

    // The change `move` would make. The evaluator is observably unchanged.
    //   InvalidArgument / NotFound  as `apply_move` (a bad day or position, a scene outside the
    //                               universe, a swap with itself, a scene not placed), or a
    //                               number that does not fit in int64;
    //   ConstraintViolation         the moved schedule breaks a limit of the calendar (`cost`
    //                               would refuse it);
    //   anything else `cost` would say about the moved schedule (a rule that refuses an actor's
    //                               days, a company move with no route).
    // On any error nothing changed.
    [[nodiscard]] Result<Delta> evaluate(const Move& move) noexcept;

    // `evaluate`, then applies the move, updates every cache and total, and remembers how to take
    // it back. Returns the delta that was applied. All-or-nothing: on an error nothing changed.
    [[nodiscard]] Result<Delta> commit(const Move& move) noexcept;

    // Takes back the last commit that is not yet undone: the schedule, every cache and the
    // totals are exactly what they were before it. `NotFound` when there is none.
    [[nodiscard]] Status undo() noexcept;

    // How many commits `undo` can still take back.
    [[nodiscard]] std::size_t undo_depth() const noexcept { return undo_stack_.size(); }

    // ---- The current state -------------------------------------------------------------------

    [[nodiscard]] const Schedule& schedule() const noexcept { return schedule_; }

    // The monetary cost of the current schedule: one total per component (what `cost` returns as
    // `monetary.total_for(component)`) and their sum. `total` is known to fit in int64.
    [[nodiscard]] Money total_of(CostComponent component) const noexcept {
        return Money{totals_[static_cast<std::size_t>(component)], profile_->currency()};
    }
    [[nodiscard]] Money total() const noexcept { return Money{total_, profile_->currency()}; }

    // The soft score of the current schedule for the weights given at creation: the raw points of
    // a kind (0 for a kind with weight 0) and the weighted total (`score_soft(...).total`).
    [[nodiscard]] std::int64_t raw_points(SoftKind kind) const noexcept {
        return raw_[static_cast<std::size_t>(kind)];
    }
    [[nodiscard]] PenaltyTotal penalty() const noexcept { return PenaltyTotal{weighted_total_}; }

    // Prices the current schedule from scratch (`cost`, `score_soft`) and checks every cache,
    // total and the shooting-day list against it. OK, or `Internal` naming the first difference.
    // For tests and for debugging an optimizer; it costs a full evaluation.
    [[nodiscard]] Status check_consistency() const noexcept;

    // Same schedule, same caches, same totals, same undo stack depth. The borrowed problem,
    // profile and context are not compared (two evaluators are compared only when they were built
    // from the same ones).
    friend bool operator==(const DeltaEvaluator& a, const DeltaEvaluator& b) noexcept;

private:
    // Minor units by component (indexed by CostComponent). Plain integers inside; `Money` at the
    // API (it has no default value), every sum through the checked helpers of the .cpp.
    using Amounts = std::array<std::int64_t, kCostComponents.size()>;

    // What is kept for one day.
    struct DayCache {
        Amounts money{};  // Location, CompanyMove and the calendar's Overtime of the day
        bool shooting = false;
        // Raw soft points of the day, by SoftKind (0 for a kind not tracked and for
        // LocationGrouping, which is not a per-day sum).
        std::array<std::int64_t, kSoftKindCount> soft{};
        // The locations used on the day, sorted, no duplicates.
        std::vector<LocationIdx> locations;

        friend bool operator==(const DayCache&, const DayCache&) noexcept = default;
    };

    // What is kept for one actor.
    struct ActorCache {
        // Every line the actor's pricing makes, summed by component: the working rule's lines
        // (ActorWorking, and Overtime for a rule that prices its own), the hold rule's lines and
        // the program's pickup lines.
        Amounts money{};
        // The days the actor works, by day, with their scene times sorted.
        std::vector<ActorDayScenes> days;

        [[nodiscard]] bool operator==(const ActorCache& other) const noexcept;
    };

    // Everything a move changes, computed on the moved schedule and not yet installed.
    struct Pending;
    // What `undo` needs to put one commit back: the inverse move and the old value of everything
    // the commit replaced, so that nothing is recomputed.
    struct UndoRecord {
        Move inverse;
        std::vector<DayIdx> days;
        std::vector<DayCache> old_days;
        std::vector<ActorIdx> actors;
        std::vector<ActorCache> old_actors;
        bool shooting_changed = false;
        std::vector<DayIdx> old_shooting_days;
        std::vector<std::pair<LocationIdx, std::int32_t>> old_location_days;
        Amounts old_totals{};
        std::int64_t old_total = 0;
        std::array<std::int64_t, kSoftKindCount> old_raw{};
        std::int64_t old_weighted_total = 0;
    };

    DeltaEvaluator(const ProblemInstance& problem, const ConstraintSet& constraints,
                   const CostProfile& profile, const SoftWeights& weights,
                   const SoftContext& context, Schedule schedule, Schedule scratch);

    // Applies `move` to `schedule_` and prices what it changed. On success the schedule IS in the
    // moved state (the caller keeps it or takes it back); on an error it is unchanged.
    [[nodiscard]] Result<Pending> prepare(const Move& move) noexcept;
    [[nodiscard]] Result<Pending> price_move(const Move& move, const std::vector<DayIdx>& days,
                                             const Move& inverse) noexcept;

    // Fills every cache from `schedule_` (create and check_consistency).
    [[nodiscard]] Status build() noexcept;

    // Compares the caches with a full evaluation: `Internal` naming the first difference.
    [[nodiscard]] Status compare_with_full(const ScheduleCost& full,
                                           const SoftScore& soft) const noexcept;

    [[nodiscard]] Result<DayCache> price_day(DayIdx day) noexcept;
    [[nodiscard]] Result<ActorCache> price_actor(ActorIdx actor, std::vector<ActorDayScenes> days,
                                                 const std::vector<DayIdx>& shooting) const noexcept;
    // The actor's scenes on `day` in the current schedule, as sorted intervals.
    [[nodiscard]] Result<std::vector<Interval>> intervals_of(ActorIdx actor,
                                                             DayIdx day) const noexcept;

    const ProblemInstance* problem_;
    const ConstraintSet* constraints_;
    const CostProfile* profile_;
    SoftWeights weights_;
    SoftContext context_;
    // The stateless built-in constraints of the kinds that are tracked per day (null when the
    // kind's weight is 0 or the kind is not a per-day sum).
    std::array<std::shared_ptr<const SoftConstraint>, kSoftKindCount> soft_;

    Schedule schedule_;
    // Empty between calls. A day of `schedule_` is copied into it so that the day can be priced
    // by the same code that prices a whole schedule (see the spec, "Why a scratch schedule").
    Schedule scratch_;

    std::vector<DayCache> days_;               // indexed by DayIdx
    std::vector<ActorCache> actors_;           // indexed by ActorIdx; empty days for an idle actor
    std::vector<std::int32_t> location_days_;  // indexed by LocationIdx: days the location is used
    std::vector<DayIdx> shooting_days_;        // days with at least one slot, increasing

    Amounts totals_{};
    std::int64_t total_ = 0;
    std::array<std::int64_t, kSoftKindCount> raw_{};
    std::int64_t weighted_total_ = 0;

    std::vector<UndoRecord> undo_stack_;
};

}  // namespace cuecut::engine
