#include "cuecut/engine/delta_evaluator.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "cuecut/engine/drop_and_pickup.hpp"

namespace cuecut::engine {

namespace {

constexpr const char* kContext = "delta evaluator";

constexpr std::size_t kOvertime = static_cast<std::size_t>(CostComponent::Overtime);
constexpr std::size_t kLocationGrouping = static_cast<std::size_t>(SoftKind::LocationGrouping);

Status invalid(std::string message, std::string context = kContext) {
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

Status internal(std::string message, std::string context = kContext) {
    return Status::error(StatusCode::Internal, std::move(message), std::move(context));
}

// ---- Checked integer arithmetic: an overflow is an error, never a wrapped number -------------

[[nodiscard]] bool checked_add(std::int64_t a, std::int64_t b, std::int64_t& out) noexcept {
    if ((b > 0 && a > std::numeric_limits<std::int64_t>::max() - b) ||
        (b < 0 && a < std::numeric_limits<std::int64_t>::min() - b)) {
        return false;
    }
    out = a + b;
    return true;
}

[[nodiscard]] bool checked_sub(std::int64_t a, std::int64_t b, std::int64_t& out) noexcept {
    if ((b < 0 && a > std::numeric_limits<std::int64_t>::max() + b) ||
        (b > 0 && a < std::numeric_limits<std::int64_t>::min() + b)) {
        return false;
    }
    out = a - b;
    return true;
}

// weight >= 0, value of either sign.
[[nodiscard]] bool checked_mul_weight(std::int64_t weight, std::int64_t value,
                                      std::int64_t& out) noexcept {
    if (weight == 0 || value == 0) {
        out = 0;
        return true;
    }
    if (value > 0 ? value > std::numeric_limits<std::int64_t>::max() / weight
                  : value < std::numeric_limits<std::int64_t>::min() / weight) {
        return false;
    }
    out = weight * value;
    return true;
}

Status overflow(const char* what) { return invalid(std::string(what) + " does not fit in int64"); }

// What a held day costs, as `cost` gives it to the drop-and-pickup program: 0 when the hold is
// unpaid (cost_evaluator.cpp, `hold_rate_of`).
Money hold_rate_of(const ActorPricing& pricing) {
    const Currency& currency = pricing.hold.currency();
    if (!pricing.hold.flag("paid").value_or(false)) {
        return Money::zero(currency);
    }
    return pricing.hold.amount("hold_day_rate").value_or(Money::zero(currency));
}

}  // namespace

// ---- Pending: everything a move changes, not yet installed ------------------------------------

struct DeltaEvaluator::Pending {
    explicit Pending(const Currency& currency) : delta(currency) {}

    Move inverse = Relocate{};
    std::vector<DayIdx> days;
    std::vector<DayCache> new_days;
    std::vector<ActorIdx> actors;
    std::vector<ActorCache> new_actors;
    bool shooting_changed = false;
    std::vector<DayIdx> new_shooting_days;
    std::vector<std::pair<LocationIdx, std::int32_t>> new_location_days;
    Amounts new_totals{};
    std::int64_t new_total = 0;
    std::array<std::int64_t, kSoftKindCount> new_raw{};
    std::int64_t new_weighted_total = 0;
    Delta delta;
};

namespace {

// Adds the amount of every line into its component's slot, or only of `only`.
Status accumulate(const CostBreakdown& from, std::array<std::int64_t, kCostComponents.size()>& into,
                  std::optional<CostComponent> only = std::nullopt) {
    for (const CostLine& line : from.lines()) {
        if (only.has_value() && line.component() != *only) {
            continue;
        }
        std::int64_t& slot = into[static_cast<std::size_t>(line.component())];
        if (!checked_add(slot, line.amount().minor_units(), slot)) {
            return overflow("a cost line sum");
        }
    }
    return Status{};
}

}  // namespace

// ---- ActorCache ------------------------------------------------------------------------------

bool DeltaEvaluator::ActorCache::operator==(const ActorCache& other) const noexcept {
    if (money != other.money || days.size() != other.days.size()) {
        return false;
    }
    for (std::size_t i = 0; i < days.size(); ++i) {
        if (days[i].day != other.days[i].day || days[i].scenes != other.days[i].scenes) {
            return false;
        }
    }
    return true;
}

// ---- Construction ----------------------------------------------------------------------------

DeltaEvaluator::DeltaEvaluator(const ProblemInstance& problem, const ConstraintSet& constraints,
                               const CostProfile& profile, const SoftWeights& weights,
                               const SoftContext& context, Schedule schedule, Schedule scratch)
    : problem_(&problem),
      constraints_(&constraints),
      profile_(&profile),
      weights_(weights),
      context_(context),
      schedule_(std::move(schedule)),
      scratch_(std::move(scratch)) {
    for (std::int32_t k = 0; k < kSoftKindCount; ++k) {
        const auto kind = static_cast<SoftKind>(k);
        // LocationGrouping is not a sum over days: it is tracked from the location counts.
        if (weights_.weight_of(kind) > 0 && kind != SoftKind::LocationGrouping) {
            soft_[static_cast<std::size_t>(k)] = make_soft_constraint(kind);
        }
    }
}

Result<DeltaEvaluator> DeltaEvaluator::create(const ProblemInstance& problem,
                                              const ConstraintSet& constraints,
                                              const CostProfile& profile,
                                              const SoftWeights& weights,
                                              const SoftContext& context,
                                              Schedule initial) noexcept {
    // The errors of the full evaluation come first and unchanged: a schedule that has no cost, or
    // a soft score that cannot be computed, has no delta either.
    const Result<ScheduleCost> full = cost(problem, constraints, initial, profile);
    if (!full.ok()) {
        return full.status();
    }
    const Result<SoftScore> soft = score_soft(weights, initial, problem, context);
    if (!soft.ok()) {
        return soft.status();
    }
    Result<Schedule> scratch = Schedule::create(problem.day_count(), problem.scene_count());
    if (!scratch.ok()) {
        return scratch.status();
    }

    DeltaEvaluator evaluator(problem, constraints, profile, weights, context, std::move(initial),
                             std::move(scratch).value());
    if (Status s = evaluator.build(); !s.ok()) {
        return s;
    }
    if (Status s = evaluator.compare_with_full(full.value(), soft.value()); !s.ok()) {
        return s;
    }
    return evaluator;
}

// ---- One actor -------------------------------------------------------------------------------

// The same pricing as `cost` does for one actor (cost_evaluator.cpp, `price_actor`), from the
// actor's own days instead of a scan of every day.
Result<DeltaEvaluator::ActorCache> DeltaEvaluator::price_actor(
    ActorIdx index, std::vector<ActorDayScenes> days,
    const std::vector<DayIdx>& shooting) const noexcept {
    ActorCache out;
    if (days.empty()) {
        return out;  // an actor with no scene needs no pricing and costs nothing
    }
    const Actor& actor = problem_->actors()[index.index()];
    const ActorPricing* pricing = profile_->find_actor(index);
    const std::string context = "actor " + actor.external_id();
    if (pricing == nullptr) {
        return Status::error(StatusCode::NotFound, "an actor with a scene has no pricing", context);
    }

    std::vector<DayIdx> worked;
    worked.reserve(days.size());
    for (const ActorDayScenes& day : days) {
        worked.push_back(day.day);
    }

    const bool may_release = actor.drop_and_pickup().allowed;
    if (may_release && pricing->hold.integer("threshold_days").has_value()) {
        return invalid(
            "an actor who may be released cannot have a tiered hold rule: the program compares "
            "one flat hold cost with the pickup",
            context);
    }
    const Result<DropAndPickupPlan> plan = plan_drop_and_pickup(DropAndPickupInput{
        actor.external_id(), worked, shooting, may_release, pricing->min_release_days,
        hold_rate_of(*pricing), pricing->pickup_fee, pricing->restart_cost});
    if (!plan.ok()) {
        return plan.status();
    }

    const ActorWork work{actor.external_id(),    worked,
                         plan.value().held_days(), days,
                         actor.contract_start(), actor.contract_stop()};
    const Result<CostBreakdown> working = profile_->registry().cost(pricing->working, work);
    if (!working.ok()) {
        return working.status();
    }
    if (pricing->overtime.has_value() &&
        !std::ranges::none_of(working.value().lines(), [](const CostLine& line) {
            return line.component() == CostComponent::Overtime;
        })) {
        return invalid(
            "the working rule prices overtime for an actor whose overtime the calendar prices: "
            "it would be paid twice",
            context);
    }
    const Result<CostBreakdown> holding = profile_->registry().cost(pricing->hold, work);
    if (!holding.ok()) {
        return holding.status();
    }

    if (Status s = accumulate(working.value(), out.money); !s.ok()) {
        return s;
    }
    if (Status s = accumulate(holding.value(), out.money); !s.ok()) {
        return s;
    }
    // The program's own hold lines are not copied: the hold rule priced those days above.
    if (Status s = accumulate(plan.value().breakdown, out.money, CostComponent::ActorPickupFee);
        !s.ok()) {
        return s;
    }
    out.days = std::move(days);
    return out;
}

Result<std::vector<Interval>> DeltaEvaluator::intervals_of(ActorIdx actor,
                                                           DayIdx day) const noexcept {
    std::vector<Interval> spans;
    for (const Slot& slot : schedule_.slots_of(day)) {
        const std::vector<ActorIdx>& cast = problem_->scenes()[slot.scene.index()].actors;
        if (std::find(cast.begin(), cast.end(), actor) == cast.end()) {
            continue;
        }
        const Result<Interval> span =
            Interval::create(Minute{slot.start_minute}, Minute{slot.end_minute});
        if (!span.ok()) {
            return span.status();
        }
        spans.push_back(span.value());
    }
    std::sort(spans.begin(), spans.end());  // pay does not depend on the slot order
    return spans;
}

// ---- One day ---------------------------------------------------------------------------------

// Location fees, company moves and calendar overtime of one day, and its soft points, priced by
// the real pricers and constraints on a schedule that holds only that day. All of them are per day
// (a move is a pair of consecutive scenes of one day, overtime is measured per day), so the
// one-day result is the day's share of the full result.
Result<DeltaEvaluator::DayCache> DeltaEvaluator::price_day(DayIdx day) noexcept {
    DayCache out;
    const std::vector<Slot>& slots = schedule_.slots_of(day);
    if (slots.empty()) {
        return out;
    }
    out.shooting = true;
    for (const Slot& slot : slots) {
        out.locations.push_back(problem_->scenes()[slot.scene.index()].location);
    }
    std::sort(out.locations.begin(), out.locations.end());
    out.locations.erase(std::unique(out.locations.begin(), out.locations.end()),
                        out.locations.end());

    std::size_t placed = 0;
    Status filled;
    for (; placed < slots.size(); ++placed) {
        filled = scratch_.add_scene(day, static_cast<std::int32_t>(placed), slots[placed]);
        if (!filled.ok()) {
            break;
        }
    }

    const auto price = [&]() -> Status {
        if (!filled.ok()) {
            return filled;
        }
        // Overtime first: a day past the calendar's limit is ConstraintViolation, as in `cost`.
        const Result<OvertimePlan> overtime = profile_->overtime().price(scratch_, *problem_);
        if (!overtime.ok()) {
            return overtime.status();
        }
        const std::vector<CostLine>& lines = overtime.value().breakdown.lines();
        for (std::size_t i = 0; i < overtime.value().actors.size(); ++i) {
            // An actor whose working rule prices overtime has no real terms: the calendar's zero
            // is not a line of the cost.
            const ActorPricing* pricing = profile_->find_actor(overtime.value().actors[i].actor);
            if (pricing != nullptr && pricing->overtime.has_value() &&
                !checked_add(out.money[kOvertime], lines[i].amount().minor_units(),
                             out.money[kOvertime])) {
                return overflow("the overtime of a day");
            }
        }
        const Result<LocationFeePlan> locations =
            profile_->location_fees().price(scratch_, *problem_);
        if (!locations.ok()) {
            return locations.status();
        }
        if (Status s = accumulate(locations.value().breakdown, out.money); !s.ok()) {
            return s;
        }
        const Result<CompanyMovePlan> moves = profile_->company_moves().price(scratch_, *problem_);
        if (!moves.ok()) {
            return moves.status();
        }
        if (Status s = accumulate(moves.value().breakdown, out.money); !s.ok()) {
            return s;
        }
        for (std::size_t k = 0; k < soft_.size(); ++k) {
            if (soft_[k] == nullptr) {
                continue;
            }
            const Result<PenaltyTotal> points = soft_[k]->evaluate(scratch_, *problem_, context_);
            if (!points.ok()) {
                return points.status();
            }
            out.soft[k] = points.value().points;
        }
        return Status{};
    };
    const Status priced = price();

    // The scratch schedule is empty between calls, on every path.
    for (std::size_t i = 0; i < placed; ++i) {
        static_cast<void>(scratch_.remove_scene(slots[i].scene));
    }
    if (!priced.ok()) {
        return priced;
    }
    return out;
}

// ---- Building the caches ---------------------------------------------------------------------

Status DeltaEvaluator::build() noexcept {
    const auto day_count = static_cast<std::size_t>(schedule_.day_count());
    days_.assign(day_count, DayCache{});
    actors_.assign(problem_->actors().size(), ActorCache{});
    location_days_.assign(problem_->locations().size(), 0);
    shooting_days_.clear();
    totals_ = {};
    total_ = 0;
    raw_ = {};
    weighted_total_ = 0;

    // What each actor does: the days they work with their scene times, as `cost` scans them.
    std::vector<std::vector<ActorDayScenes>> by_actor(problem_->actors().size());
    for (std::int32_t d = 0; d < schedule_.day_count(); ++d) {
        const DayIdx day{d};
        const std::vector<Slot>& slots = schedule_.slots_of(day);
        if (slots.empty()) {
            continue;
        }
        Result<DayCache> priced = price_day(day);
        if (!priced.ok()) {
            return priced.status();
        }
        for (const LocationIdx location : priced.value().locations) {
            ++location_days_[location.index()];
        }
        days_[day.index()] = std::move(priced).value();
        shooting_days_.push_back(day);

        std::map<std::int32_t, std::vector<Interval>> today;
        for (const Slot& slot : slots) {
            const Result<Interval> span =
                Interval::create(Minute{slot.start_minute}, Minute{slot.end_minute});
            if (!span.ok()) {
                return span.status();
            }
            for (const ActorIdx actor : problem_->scenes()[slot.scene.index()].actors) {
                today[actor.value()].push_back(span.value());
            }
        }
        for (auto& [actor, spans] : today) {
            std::sort(spans.begin(), spans.end());
            by_actor[static_cast<std::size_t>(actor)].push_back(
                ActorDayScenes{day, std::move(spans)});
        }
    }
    for (std::size_t a = 0; a < by_actor.size(); ++a) {
        if (by_actor[a].empty()) {
            continue;
        }
        Result<ActorCache> priced =
            price_actor(ActorIdx{static_cast<std::int32_t>(a)}, std::move(by_actor[a]),
                        shooting_days_);
        if (!priced.ok()) {
            return priced.status();
        }
        actors_[a] = std::move(priced).value();
    }

    // Money: the actors' amounts and the days' amounts, by component.
    const auto add_all = [&](const Amounts& part) -> Status {
        for (std::size_t k = 0; k < totals_.size(); ++k) {
            if (!checked_add(totals_[k], part[k], totals_[k])) {
                return overflow("a component total");
            }
        }
        return Status{};
    };
    for (const ActorCache& actor : actors_) {
        if (Status s = add_all(actor.money); !s.ok()) {
            return s;
        }
    }
    for (const DayCache& day : days_) {
        if (Status s = add_all(day.money); !s.ok()) {
            return s;
        }
    }
    for (const std::int64_t part : totals_) {
        if (!checked_add(total_, part, total_)) {
            return overflow("the total cost");
        }
    }

    // Soft points: the sum of the days, and LocationGrouping from the location counts.
    for (std::size_t k = 0; k < raw_.size(); ++k) {
        if (soft_[k] != nullptr) {
            for (const DayCache& day : days_) {
                raw_[k] += day.soft[k];
            }
        }
    }
    if (weights_.location_grouping > 0) {
        for (const std::int32_t used : location_days_) {
            raw_[kLocationGrouping] += std::max<std::int32_t>(0, used - 1);
        }
    }
    for (std::int32_t k = 0; k < kSoftKindCount; ++k) {
        const auto kind = static_cast<std::size_t>(k);
        std::int64_t weighted = 0;
        if (!checked_mul_weight(weights_.weight_of(static_cast<SoftKind>(k)), raw_[kind],
                                weighted) ||
            !checked_add(weighted_total_, weighted, weighted_total_)) {
            return overflow("the weighted soft total");
        }
    }
    return Status{};
}

Status DeltaEvaluator::compare_with_full(const ScheduleCost& full,
                                         const SoftScore& soft) const noexcept {
    for (const CostComponent component : kCostComponents) {
        const Result<Money> expected = full.monetary.total_for(component);
        if (!expected.ok()) {
            return expected.status();
        }
        const auto index = static_cast<std::size_t>(component);
        if (expected.value().minor_units() != totals_[index]) {
            return internal(std::string("the cached ") + std::string(component_name(component)) +
                            " total is " + std::to_string(totals_[index]) +
                            " but the full cost is " +
                            std::to_string(expected.value().minor_units()));
        }
    }
    const Result<Money> total = full.monetary.total();
    if (!total.ok()) {
        return total.status();
    }
    if (total.value().minor_units() != total_) {
        return internal("the cached total cost is " + std::to_string(total_) +
                        " but the full cost is " + std::to_string(total.value().minor_units()));
    }
    std::array<bool, kSoftKindCount> seen{};
    for (const SoftPenaltyLine& line : soft.lines) {
        const auto kind = static_cast<std::size_t>(line.kind);
        seen[kind] = true;
        if (line.raw != raw_[kind]) {
            return internal(std::string("the cached ") + std::string(soft_kind_name(line.kind)) +
                            " penalty is " + std::to_string(raw_[kind]) +
                            " but the full score is " + std::to_string(line.raw));
        }
    }
    for (std::size_t k = 0; k < seen.size(); ++k) {
        if (!seen[k] && raw_[k] != 0) {
            return internal("a soft kind without a weight has a cached penalty");
        }
    }
    if (soft.total.points != weighted_total_) {
        return internal("the cached weighted soft total is " + std::to_string(weighted_total_) +
                        " but the full score is " + std::to_string(soft.total.points));
    }
    return Status{};
}

// ---- Pricing a move --------------------------------------------------------------------------

Result<DeltaEvaluator::Pending> DeltaEvaluator::prepare(const Move& move) noexcept {
    // Which days the move changes, read BEFORE it is applied.
    const Result<std::vector<DayIdx>> affected = affected_days(schedule_, move);
    if (!affected.ok()) {
        return affected.status();
    }
    const Result<Move> inverse = apply_move(schedule_, move);
    if (!inverse.ok()) {
        return inverse.status();
    }
    Result<Pending> pending = price_move(move, affected.value(), inverse.value());
    if (!pending.ok()) {
        if (Status s = undo_move(schedule_, inverse.value()); !s.ok()) {
            return internal("the move could not be put back: " + s.to_string());
        }
        return pending.status();
    }
    return pending;
}

// Prices what `move` (already applied to `schedule_`) changed: the affected days, and the actors of
// the moved scenes, plus the actors whose gaps hold a day that became empty or non-empty.
Result<DeltaEvaluator::Pending> DeltaEvaluator::price_move(const Move& move,
                                                           const std::vector<DayIdx>& days,
                                                           const Move& inverse) noexcept {
    const Currency& currency = profile_->currency();
    Pending p(currency);
    p.inverse = inverse;
    p.days = days;

    std::array<SceneIdx, 2> named{};
    std::size_t named_count = 0;
    if (const auto* relocate = std::get_if<Relocate>(&move)) {
        named[0] = relocate->scene;
        named_count = 1;
    } else if (const auto* swap = std::get_if<Swap>(&move)) {
        named[0] = swap->a;
        named[1] = swap->b;
        named_count = 2;
    } else {
        return internal("unknown kind of move");
    }
    if (days.empty() || days.size() > 2) {
        return internal("a move must change one or two days");
    }

    // The affected days: fees, moves, calendar overtime and the days' soft points.
    std::vector<DayIdx> toggled;  // days that became empty or non-empty
    for (const DayIdx day : days) {
        Result<DayCache> priced = price_day(day);
        if (!priced.ok()) {
            return priced.status();
        }
        if (priced.value().shooting != days_[day.index()].shooting) {
            toggled.push_back(day);
        }
        p.new_days.push_back(std::move(priced).value());
    }

    // The shooting days of the whole schedule: a gap counts them.
    if (!toggled.empty()) {
        p.shooting_changed = true;
        p.new_shooting_days = shooting_days_;
        for (const DayIdx day : toggled) {
            const auto at =
                std::lower_bound(p.new_shooting_days.begin(), p.new_shooting_days.end(), day);
            if (!days_[day.index()].shooting) {
                p.new_shooting_days.insert(at, day);  // the day is shot now
            } else {
                p.new_shooting_days.erase(at);  // the day has no scene now
            }
        }
    }
    const std::vector<DayIdx>& shooting = p.shooting_changed ? p.new_shooting_days : shooting_days_;

    // The actors to price again. A move inside one day changes no actor's times, but pricing the
    // actors of the moved scenes anyway keeps the rule simple and costs a few actors.
    std::vector<ActorIdx> moved_cast;
    for (std::size_t i = 0; i < named_count; ++i) {
        for (const ActorIdx actor : problem_->scenes()[named[i].index()].actors) {
            moved_cast.push_back(actor);
        }
    }
    std::sort(moved_cast.begin(), moved_cast.end());
    moved_cast.erase(std::unique(moved_cast.begin(), moved_cast.end()), moved_cast.end());

    std::vector<ActorIdx> recompute = moved_cast;
    if (!toggled.empty()) {
        for (std::size_t a = 0; a < actors_.size(); ++a) {
            const std::vector<ActorDayScenes>& worked = actors_[a].days;
            if (worked.empty()) {
                continue;
            }
            for (const DayIdx day : toggled) {
                if (worked.front().day < day && day < worked.back().day) {
                    recompute.push_back(ActorIdx{static_cast<std::int32_t>(a)});
                    break;
                }
            }
        }
        std::sort(recompute.begin(), recompute.end());
        recompute.erase(std::unique(recompute.begin(), recompute.end()), recompute.end());
    }
    for (const ActorIdx actor : recompute) {
        std::vector<ActorDayScenes> worked = actors_[actor.index()].days;
        if (std::binary_search(moved_cast.begin(), moved_cast.end(), actor)) {
            // Their times on the affected days may differ now: read those days again.
            for (const DayIdx day : days) {
                Result<std::vector<Interval>> spans = intervals_of(actor, day);
                if (!spans.ok()) {
                    return spans.status();
                }
                const auto at =
                    std::lower_bound(worked.begin(), worked.end(), day,
                                     [](const ActorDayScenes& x, DayIdx y) { return x.day < y; });
                const bool present = at != worked.end() && at->day == day;
                if (spans.value().empty()) {
                    if (present) {
                        worked.erase(at);
                    }
                } else if (present) {
                    at->scenes = std::move(spans).value();
                } else {
                    worked.insert(at, ActorDayScenes{day, std::move(spans).value()});
                }
            }
        }
        Result<ActorCache> priced = price_actor(actor, std::move(worked), shooting);
        if (!priced.ok()) {
            return priced.status();
        }
        p.actors.push_back(actor);
        p.new_actors.push_back(std::move(priced).value());
    }

    // Raw soft points: the days' share, and LocationGrouping from the location counts.
    std::array<std::int64_t, kSoftKindCount> raw_delta{};
    for (std::size_t j = 0; j < days.size(); ++j) {
        for (std::size_t k = 0; k < raw_delta.size(); ++k) {
            std::int64_t change = 0;
            if (!checked_sub(p.new_days[j].soft[k], days_[days[j].index()].soft[k], change) ||
                !checked_add(raw_delta[k], change, raw_delta[k])) {
                return overflow("a soft penalty");
            }
        }
    }
    std::vector<LocationIdx> touched;
    for (std::size_t j = 0; j < days.size(); ++j) {
        const std::vector<LocationIdx>& before = days_[days[j].index()].locations;
        touched.insert(touched.end(), before.begin(), before.end());
        touched.insert(touched.end(), p.new_days[j].locations.begin(),
                       p.new_days[j].locations.end());
    }
    std::sort(touched.begin(), touched.end());
    touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
    for (const LocationIdx location : touched) {
        const std::int32_t before = location_days_[location.index()];
        std::int32_t after = before;
        for (std::size_t j = 0; j < days.size(); ++j) {
            const std::vector<LocationIdx>& was = days_[days[j].index()].locations;
            const std::vector<LocationIdx>& now = p.new_days[j].locations;
            after -= std::binary_search(was.begin(), was.end(), location) ? 1 : 0;
            after += std::binary_search(now.begin(), now.end(), location) ? 1 : 0;
        }
        if (after < 0) {
            return internal("a location is used on a negative number of days");
        }
        if (after != before) {
            p.new_location_days.emplace_back(location, after);
            raw_delta[kLocationGrouping] +=
                std::max<std::int32_t>(0, after - 1) - std::max<std::int32_t>(0, before - 1);
        }
    }

    // Money: the new entries minus the old ones, by component.
    Amounts delta{};
    const auto change_of = [&delta](const Amounts& now, const Amounts& before) -> Status {
        for (std::size_t k = 0; k < delta.size(); ++k) {
            std::int64_t change = 0;
            if (!checked_sub(now[k], before[k], change) ||
                !checked_add(delta[k], change, delta[k])) {
                return overflow("a component change");
            }
        }
        return Status{};
    };
    for (std::size_t j = 0; j < days.size(); ++j) {
        if (Status s = change_of(p.new_days[j].money, days_[days[j].index()].money); !s.ok()) {
            return s;
        }
    }
    for (std::size_t i = 0; i < p.actors.size(); ++i) {
        if (Status s = change_of(p.new_actors[i].money, actors_[p.actors[i].index()].money);
            !s.ok()) {
            return s;
        }
    }
    std::int64_t total_delta = 0;
    for (std::size_t k = 0; k < delta.size(); ++k) {
        if (!checked_add(totals_[k], delta[k], p.new_totals[k]) ||
            !checked_add(total_delta, delta[k], total_delta)) {
            return overflow("a component total");
        }
        p.delta.cost[k] = Money{delta[k], currency};
    }
    if (!checked_add(total_, total_delta, p.new_total)) {
        return overflow("the total cost");
    }
    p.delta.total = Money{total_delta, currency};

    // Points: weighted with the profile's weights, never mixed with money.
    p.new_raw = raw_;
    std::int64_t weighted_delta_total = 0;
    for (std::int32_t k = 0; k < kSoftKindCount; ++k) {
        const auto kind = static_cast<SoftKind>(k);
        const std::int32_t weight = weights_.weight_of(kind);
        const auto slot = static_cast<std::size_t>(k);
        if (weight == 0) {
            continue;
        }
        std::int64_t after = 0;
        std::int64_t weighted_after = 0;
        std::int64_t weighted_delta = 0;
        if (!checked_add(raw_[slot], raw_delta[slot], after) ||
            !checked_mul_weight(weight, after, weighted_after) ||
            !checked_mul_weight(weight, raw_delta[slot], weighted_delta) ||
            !checked_add(weighted_delta_total, weighted_delta, weighted_delta_total)) {
            return overflow("a weighted soft value");
        }
        if (after < 0) {
            return internal("a soft penalty became negative");
        }
        p.new_raw[slot] = after;
        p.delta.soft.lines.push_back(SoftDeltaLine{kind, raw_delta[slot], weight, weighted_delta});
    }
    if (!checked_add(weighted_total_, weighted_delta_total, p.new_weighted_total)) {
        return overflow("the weighted soft total");
    }
    p.delta.soft.total = PenaltyTotal{weighted_delta_total};
    return p;
}

Result<Delta> DeltaEvaluator::evaluate(const Move& move) noexcept {
    Result<Pending> pending = prepare(move);
    if (!pending.ok()) {
        return pending.status();
    }
    // `prepare` left the moved schedule in place: take it back.
    if (Status s = undo_move(schedule_, pending.value().inverse); !s.ok()) {
        return internal("the move could not be put back: " + s.to_string());
    }
    return std::move(pending).value().delta;
}

Result<Delta> DeltaEvaluator::commit(const Move& move) noexcept {
    Result<Pending> prepared = prepare(move);
    if (!prepared.ok()) {
        return prepared.status();
    }
    Pending& p = prepared.value();

    UndoRecord saved;
    saved.inverse = p.inverse;
    saved.days = p.days;
    for (const DayIdx day : p.days) {
        saved.old_days.push_back(std::move(days_[day.index()]));
    }
    saved.actors = p.actors;
    for (const ActorIdx actor : p.actors) {
        saved.old_actors.push_back(std::move(actors_[actor.index()]));
    }
    saved.shooting_changed = p.shooting_changed;
    if (p.shooting_changed) {
        saved.old_shooting_days = std::move(shooting_days_);
    }
    for (const auto& [location, used] : p.new_location_days) {
        saved.old_location_days.emplace_back(location, location_days_[location.index()]);
        location_days_[location.index()] = used;
    }
    saved.old_totals = totals_;
    saved.old_total = total_;
    saved.old_raw = raw_;
    saved.old_weighted_total = weighted_total_;

    for (std::size_t j = 0; j < p.days.size(); ++j) {
        days_[p.days[j].index()] = std::move(p.new_days[j]);
    }
    for (std::size_t i = 0; i < p.actors.size(); ++i) {
        actors_[p.actors[i].index()] = std::move(p.new_actors[i]);
    }
    if (p.shooting_changed) {
        shooting_days_ = std::move(p.new_shooting_days);
    }
    totals_ = p.new_totals;
    total_ = p.new_total;
    raw_ = p.new_raw;
    weighted_total_ = p.new_weighted_total;

    undo_stack_.push_back(std::move(saved));
    return std::move(p).delta;
}

Status DeltaEvaluator::undo() noexcept {
    if (undo_stack_.empty()) {
        return Status::error(StatusCode::NotFound, "there is no committed move to undo", kContext);
    }
    UndoRecord& saved = undo_stack_.back();
    if (Status s = undo_move(schedule_, saved.inverse); !s.ok()) {
        return internal("the committed move could not be put back: " + s.to_string());
    }
    for (std::size_t j = 0; j < saved.days.size(); ++j) {
        days_[saved.days[j].index()] = std::move(saved.old_days[j]);
    }
    for (std::size_t i = 0; i < saved.actors.size(); ++i) {
        actors_[saved.actors[i].index()] = std::move(saved.old_actors[i]);
    }
    if (saved.shooting_changed) {
        shooting_days_ = std::move(saved.old_shooting_days);
    }
    for (const auto& [location, used] : saved.old_location_days) {
        location_days_[location.index()] = used;
    }
    totals_ = saved.old_totals;
    total_ = saved.old_total;
    raw_ = saved.old_raw;
    weighted_total_ = saved.old_weighted_total;
    undo_stack_.pop_back();
    return Status{};
}

// ---- Checking the caches ---------------------------------------------------------------------

Status DeltaEvaluator::check_consistency() const noexcept {
    if (Status s = schedule_.check_consistency(); !s.ok()) {
        return internal("the evaluator's schedule is inconsistent: " + s.to_string());
    }
    const Result<ScheduleCost> full = cost(*problem_, *constraints_, schedule_, *profile_);
    if (!full.ok()) {
        return internal("the current schedule has no cost: " + full.status().to_string());
    }
    const Result<SoftScore> soft = score_soft(weights_, schedule_, *problem_, context_);
    if (!soft.ok()) {
        return internal("the current schedule has no soft score: " + soft.status().to_string());
    }
    if (Status s = compare_with_full(full.value(), soft.value()); !s.ok()) {
        return s;
    }

    // Every cache, against a rebuild from the schedule alone.
    DeltaEvaluator fresh(*this);
    if (Status s = fresh.build(); !s.ok()) {
        return internal("the caches could not be rebuilt: " + s.to_string());
    }
    for (std::size_t d = 0; d < days_.size(); ++d) {
        if (!(days_[d] == fresh.days_[d])) {
            return internal("the cache of day " + std::to_string(d) + " differs from a rebuild");
        }
    }
    for (std::size_t a = 0; a < actors_.size(); ++a) {
        if (!(actors_[a] == fresh.actors_[a])) {
            return internal("the cache of actor " + problem_->actors()[a].external_id() +
                            " differs from a rebuild");
        }
    }
    if (location_days_ != fresh.location_days_) {
        return internal("the location day counts differ from a rebuild");
    }
    if (shooting_days_ != fresh.shooting_days_) {
        return internal("the list of shooting days differs from a rebuild");
    }
    return Status{};
}

bool operator==(const DeltaEvaluator& a, const DeltaEvaluator& b) noexcept {
    return a.schedule_ == b.schedule_ && a.days_ == b.days_ && a.actors_ == b.actors_ &&
           a.location_days_ == b.location_days_ && a.shooting_days_ == b.shooting_days_ &&
           a.totals_ == b.totals_ && a.total_ == b.total_ && a.raw_ == b.raw_ &&
           a.weighted_total_ == b.weighted_total_ &&
           a.undo_stack_.size() == b.undo_stack_.size();
}

}  // namespace cuecut::engine
