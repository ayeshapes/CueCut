#include "cuecut/engine/cost_evaluator.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cuecut/engine/actor_hold_rules.hpp"
#include "cuecut/engine/actor_payment_rules.hpp"
#include "cuecut/engine/drop_and_pickup.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

constexpr std::int64_t kStraightTimePercent = 100;

Status invalid(std::string message, std::string context) {
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

std::string actor_context(ActorIdx actor) { return "actor index " + std::to_string(actor.value()); }

// A working-day rule of one of these types prices overtime itself: `hourly` pays every minute on
// call at straight time, `hourly_overtime` has its own overtime line. Any other type is taken not
// to (and `cost` checks the lines it returns).
bool rule_prices_overtime(std::string_view type) {
    return type == kHourlyType || type == kHourlyOvertimeType;
}

// ---- Profile checks ------------------------------------------------------------------------

Status check_money(const Money& amount, const Currency& currency, const char* what,
                   const std::string& context) {
    if (amount.currency() != currency) {
        return invalid(std::string(what) + " must be in the currency of the profile", context);
    }
    if (amount.minor_units() < 0) {
        return invalid(std::string(what) + " must not be negative", context);
    }
    return Status{};
}

Status check_actor_pricing(const ActorPricing& pricing, const Currency& currency) {
    const std::string context = actor_context(pricing.actor);
    if (!pricing.actor.valid()) {
        return invalid("an actor pricing needs a valid actor index", context);
    }
    if (Status s = check_money(pricing.pickup_fee, currency, "a pickup fee", context); !s.ok()) {
        return s;
    }
    if (Status s = check_money(pricing.restart_cost, currency, "a re-start cost", context);
        !s.ok()) {
        return s;
    }
    if (pricing.min_release_days < 1) {
        return invalid("min_release_days must be at least 1",
                       context + ", min_release_days=" + std::to_string(pricing.min_release_days));
    }
    if (pricing.working.currency() != currency || pricing.hold.currency() != currency) {
        return invalid("a payment config must be in the currency of the profile", context);
    }
    if (pricing.hold.type() != kActorHoldType) {
        return invalid("the hold config must be of type actor_hold",
                       context + ", type=" + pricing.hold.type());
    }
    const bool rule_pays = rule_prices_overtime(pricing.working.type());
    if (pricing.overtime.has_value()) {
        if (Status s =
                check_money(pricing.overtime->hourly_rate, currency, "an overtime rate", context);
            !s.ok()) {
            return s;
        }
        if (pricing.overtime->multiplier_percent < kStraightTimePercent) {
            return invalid(
                "an overtime multiplier is a percentage of at least 100",
                context + ", multiplier=" + std::to_string(pricing.overtime->multiplier_percent));
        }
        if (rule_pays) {
            return invalid(
                "overtime would be paid twice: the actor has overtime terms and the working rule "
                "already pays it",
                context + ", rule=" + pricing.working.type());
        }
    } else if (!rule_pays) {
        return invalid(
            "overtime would be free: the actor has no overtime terms and the working rule does "
            "not price it",
            context + ", rule=" + pricing.working.type());
    }
    return Status{};
}

// ---- Breakdown helpers ---------------------------------------------------------------------

Status append_line(CostBreakdown& into, const CostLine& line) {
    return into.add_line(CostLineSpec{line.component(), line.resource_id(), line.days(),
                                      line.amount(), line.note()});
}

// Adds every line of `from`, in order, or only those of `only` when given.
Status append(CostBreakdown& into, const CostBreakdown& from,
              std::optional<CostComponent> only = std::nullopt) {
    for (const CostLine& line : from.lines()) {
        if (only.has_value() && line.component() != *only) {
            continue;
        }
        if (Status s = append_line(into, line); !s.ok()) {
            return s;
        }
    }
    return Status{};
}

// ---- What each actor does ------------------------------------------------------------------

struct Scan {
    // Indexed by actor: the days the actor works, with their scene times.
    std::vector<std::vector<ActorDayScenes>> by_actor;
    // Every day with at least one slot.
    std::vector<DayIdx> shooting_days;
};

Result<Scan> scan(const Schedule& schedule, const ProblemInstance& instance) {
    Scan result;
    result.by_actor.resize(instance.actors().size());
    for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
        const DayIdx day{d};
        const std::vector<Slot>& slots = schedule.slots_of(day);
        if (slots.empty()) {
            continue;
        }
        result.shooting_days.push_back(day);
        std::map<std::int32_t, std::vector<Interval>> today;
        for (const Slot& slot : slots) {
            const Result<Interval> span =
                Interval::create(Minute{slot.start_minute}, Minute{slot.end_minute});
            if (!span.ok()) {
                return span.status();
            }
            for (const ActorIdx actor : instance.scenes()[slot.scene.index()].actors) {
                today[actor.value()].push_back(span.value());
            }
        }
        for (auto& [actor, spans] : today) {
            std::sort(spans.begin(), spans.end());  // pay does not depend on the slot order
            result.by_actor[static_cast<std::size_t>(actor)].push_back(
                ActorDayScenes{day, std::move(spans)});
        }
    }
    return result;
}

Status check_same_problem(const Schedule& schedule, const ProblemInstance& instance) {
    if (schedule.scene_count() != instance.scene_count() ||
        schedule.day_count() != instance.day_count()) {
        return invalid("the schedule is not for this instance",
                       "schedule has " + std::to_string(schedule.scene_count()) + " scenes and " +
                           std::to_string(schedule.day_count()) + " days, instance has " +
                           std::to_string(instance.scene_count()) + " scenes and " +
                           std::to_string(instance.day_count()) + " days");
    }
    return Status{};
}

Status check_all_placed(const Schedule& schedule, const ProblemInstance& instance) {
    std::size_t count = 0;
    std::string names;
    for (std::int32_t i = 0; i < instance.scene_count(); ++i) {
        if (!schedule.is_scheduled(SceneIdx{i})) {
            names += (count++ == 0 ? "" : ", ") +
                     instance.scenes()[static_cast<std::size_t>(i)].external_id;
        }
    }
    if (count == 0) {
        return Status{};
    }
    return Status::error(
        StatusCode::ConstraintViolation,
        std::to_string(count) + " scene(s) are not placed: only a complete schedule has a cost",
        "scenes: " + names);
}

// Every actor with a scene must have a pricing: how many do not, and the first.
Status check_priced(const Scan& scanned, const ProblemInstance& instance,
                    const CostProfile& profile) {
    std::size_t count = 0;
    std::string first;
    for (std::size_t a = 0; a < scanned.by_actor.size(); ++a) {
        if (scanned.by_actor[a].empty() ||
            profile.find_actor(ActorIdx{static_cast<std::int32_t>(a)}) != nullptr) {
            continue;
        }
        if (count++ == 0) {
            first = "actor " + instance.actors()[a].external_id();
        }
    }
    if (count == 0) {
        return Status{};
    }
    return Status::error(StatusCode::NotFound,
                         std::to_string(count) + " actor(s) have a scene and no pricing",
                         "first: " + first);
}

// The hold day rate the drop-and-pickup program compares with the pickup: what a held day costs.
// An unpaid hold costs nothing.
Money hold_rate_of(const ActorPricing& pricing) {
    const Currency& currency = pricing.hold.currency();
    if (!pricing.hold.flag("paid").value_or(false)) {
        return Money::zero(currency);
    }
    return pricing.hold.amount("hold_day_rate").value_or(Money::zero(currency));
}

// Prices one actor: the working days, the held days and the pickups, into `out`.
Status price_actor(ActorIdx index, const Scan& scanned, const ProblemInstance& instance,
                   const CostProfile& profile, CostBreakdown& out) {
    const std::size_t a = index.index();
    const Actor& actor = instance.actors()[a];
    const ActorPricing& pricing = *profile.find_actor(index);
    const std::string context = "actor " + actor.external_id();

    std::vector<DayIdx> worked;
    worked.reserve(scanned.by_actor[a].size());
    for (const ActorDayScenes& day : scanned.by_actor[a]) {
        worked.push_back(day.day);
    }

    const bool may_release = actor.drop_and_pickup().allowed;
    if (may_release && pricing.hold.integer("threshold_days").has_value()) {
        return invalid(
            "an actor who may be released cannot have a tiered hold rule: the program compares "
            "one flat hold cost with the pickup",
            context);
    }

    const Result<DropAndPickupPlan> plan = plan_drop_and_pickup(DropAndPickupInput{
        actor.external_id(), worked, scanned.shooting_days, may_release, pricing.min_release_days,
        hold_rate_of(pricing), pricing.pickup_fee, pricing.restart_cost});
    if (!plan.ok()) {
        return plan.status();
    }

    const ActorWork work{actor.external_id(),      worked,
                         plan.value().held_days(), scanned.by_actor[a],
                         actor.contract_start(),   actor.contract_stop()};
    const Result<CostBreakdown> working = profile.registry().cost(pricing.working, work);
    if (!working.ok()) {
        return working.status();
    }
    if (pricing.overtime.has_value() &&
        !std::ranges::none_of(working.value().lines(), [](const CostLine& line) {
            return line.component() == CostComponent::Overtime;
        })) {
        return invalid(
            "the working rule prices overtime for an actor whose overtime the calendar prices: "
            "it would be paid twice",
            context);
    }
    const Result<CostBreakdown> holding = profile.registry().cost(pricing.hold, work);
    if (!holding.ok()) {
        return holding.status();
    }

    if (Status s = append(out, working.value()); !s.ok()) {
        return s;
    }
    if (Status s = append(out, holding.value()); !s.ok()) {
        return s;
    }
    // The program's own hold lines are not copied: the hold rule priced those days above.
    return append(out, plan.value().breakdown, CostComponent::ActorPickupFee);
}

}  // namespace

// ---- CostProfile ---------------------------------------------------------------------------

Result<CostProfile> CostProfile::create(Spec spec) noexcept {
    if (spec.registry == nullptr) {
        return invalid("a cost profile needs a payment rule registry", "registry");
    }
    for (const ActorPricing& pricing : spec.actors) {
        if (Status s = check_actor_pricing(pricing, spec.currency); !s.ok()) {
            return s;
        }
    }
    if (spec.move_rates.rate_per_hour.currency() != spec.currency ||
        spec.move_rates.fixed_charge.currency() != spec.currency) {
        return invalid("the company move rates must be in the currency of the profile",
                       "move_rates");
    }

    std::stable_sort(
        spec.actors.begin(), spec.actors.end(),
        [](const ActorPricing& x, const ActorPricing& y) { return x.actor < y.actor; });
    const auto duplicate = std::adjacent_find(
        spec.actors.begin(), spec.actors.end(),
        [](const ActorPricing& x, const ActorPricing& y) { return x.actor == y.actor; });
    if (duplicate != spec.actors.end()) {
        return Status::error(StatusCode::AlreadyExists, "an actor has two pricings",
                             actor_context(duplicate->actor));
    }

    Result<LocationFees> fees = LocationFees::create(spec.currency, std::move(spec.locations));
    if (!fees.ok()) {
        return fees.status();
    }
    Result<CompanyMoveCosting> moves = CompanyMoveCosting::create(spec.travel, spec.move_rates);
    if (!moves.ok()) {
        return moves.status();
    }

    // Every actor gets terms, so that the calendar can measure the whole schedule; an actor who has
    // none gets a rate of 0, and `cost` keeps only the overtime of actors whose terms are real.
    std::vector<ActorOvertimeTerms> terms;
    terms.reserve(spec.actors.size());
    for (const ActorPricing& pricing : spec.actors) {
        terms.push_back(pricing.overtime.has_value()
                            ? ActorOvertimeTerms{pricing.actor, pricing.overtime->hourly_rate,
                                                 pricing.overtime->multiplier_percent}
                            : ActorOvertimeTerms{pricing.actor, Money::zero(spec.currency),
                                                 kStraightTimePercent});
    }
    Result<OvertimeCosting> overtime = OvertimeCosting::create(spec.currency, std::move(terms));
    if (!overtime.ok()) {
        return overtime.status();
    }

    return CostProfile{
        spec.currency,           std::move(spec.registry), std::move(spec.actors),
        std::move(fees).value(), std::move(moves).value(), std::move(overtime).value()};
}

const ActorPricing* CostProfile::find_actor(ActorIdx actor) const noexcept {
    const auto found = std::lower_bound(
        actors_.begin(), actors_.end(), actor,
        [](const ActorPricing& pricing, ActorIdx wanted) { return pricing.actor < wanted; });
    return (found != actors_.end() && found->actor == actor) ? &*found : nullptr;
}

bool CostProfile::working_rule_prices_overtime(ActorIdx actor) const noexcept {
    const ActorPricing* pricing = find_actor(actor);
    return pricing != nullptr && !pricing->overtime.has_value();
}

// ---- cost ----------------------------------------------------------------------------------

Result<ScheduleCost> cost(const ProblemInstance& problem, const ConstraintSet& /*constraints*/,
                          const Schedule& schedule, const CostProfile& profile) noexcept {
    // Hard problems first: a schedule that is not for the instance, is not complete or breaks the
    // calendar has no cost. (Soft constraints are not scored until v0.5.)
    if (Status s = check_same_problem(schedule, problem); !s.ok()) {
        return s;
    }
    if (Status s = check_all_placed(schedule, problem); !s.ok()) {
        return s;
    }
    if (const Result<std::vector<DayOvertime>> days =
            compute_day_overtime(schedule, problem.calendar());
        !days.ok()) {
        return days.status();
    }

    const Result<Scan> scanned = scan(schedule, problem);
    if (!scanned.ok()) {
        return scanned.status();
    }
    if (Status s = check_priced(scanned.value(), problem, profile); !s.ok()) {
        return s;
    }

    CostBreakdown monetary{profile.currency()};
    for (std::size_t a = 0; a < scanned.value().by_actor.size(); ++a) {
        if (scanned.value().by_actor[a].empty()) {
            continue;
        }
        if (Status s = price_actor(ActorIdx{static_cast<std::int32_t>(a)}, scanned.value(), problem,
                                   profile, monetary);
            !s.ok()) {
            return s;
        }
    }

    const Result<LocationFeePlan> locations = profile.location_fees().price(schedule, problem);
    if (!locations.ok()) {
        return locations.status();
    }
    if (Status s = append(monetary, locations.value().breakdown); !s.ok()) {
        return s;
    }

    const Result<CompanyMovePlan> moves = profile.company_moves().price(schedule, problem);
    if (!moves.ok()) {
        return moves.status();
    }
    if (Status s = append(monetary, moves.value().breakdown); !s.ok()) {
        return s;
    }

    const Result<OvertimePlan> overtime = profile.overtime().price(schedule, problem);
    if (!overtime.ok()) {
        return overtime.status();
    }
    // One line per entry, in the same order. An actor whose working rule prices overtime has no
    // real terms: the calendar's zero is not a line of the cost.
    const std::vector<CostLine>& overtime_lines = overtime.value().breakdown.lines();
    for (std::size_t i = 0; i < overtime.value().actors.size(); ++i) {
        const ActorPricing* pricing = profile.find_actor(overtime.value().actors[i].actor);
        if (pricing != nullptr && pricing->overtime.has_value()) {
            if (Status s = append_line(monetary, overtime_lines[i]); !s.ok()) {
                return s;
            }
        }
    }

    if (const Result<Money> total = monetary.total(); !total.ok()) {
        return total.status();
    }
    return ScheduleCost{std::move(monetary), PenaltyTotal{}};
}

}  // namespace cuecut::engine
