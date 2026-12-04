#include "cuecut/engine/overtime.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

// A multiplier is a percentage out of 100, and a rate is per hour of 60 minutes, so an overtime
// amount divides by 100 * 60 = 6000. The same figure as the hourly overtime rule's
// (actor_payment_rules.cpp), which this does not reuse because that one is private to its file.
constexpr std::int64_t kMinPercent = 100;
constexpr std::int64_t kPercentTimesMinutesPerHour = kMinPercent * 60;

// From the start of the earliest slot to the end of the latest, as minutes since midnight.
struct Span {
    std::int32_t start;
    std::int32_t end;

    [[nodiscard]] std::int32_t length() const noexcept { return end - start; }
};

// The span of a non-empty list of slots. A Schedule keeps every slot within one day
// (0 <= start < end <= 1440), so the lengths below are at most 1440 and never overflow.
Span span_of(const std::vector<Slot>& slots) {
    Span span{slots.front().start_minute, slots.front().end_minute};
    for (const Slot& slot : slots) {
        span.start = std::min(span.start, slot.start_minute);
        span.end = std::max(span.end, slot.end_minute);
    }
    return span;
}

// rate * minutes * percent / 6000, rounded half up: the product is exact (checked for overflow at
// each step), so the only rounding is the one division.
Result<Money> overtime_pay(const Money& rate, std::int64_t minutes, std::int64_t percent) {
    const Result<Money> by_minutes = multiply(rate, minutes);
    if (!by_minutes.ok()) {
        return by_minutes.status();
    }
    const Result<Money> by_percent = multiply(by_minutes.value(), percent);
    if (!by_percent.ok()) {
        return by_percent.status();
    }
    return divide(by_percent.value(), kPercentTimesMinutesPerHour, RoundingMode::HalfUp);
}

// One line for the single day `day`, charged to `actor_id`.
Status add_overtime_line(CostBreakdown& breakdown, std::string actor_id, DayIdx day,
                         const Money& amount, std::string note) {
    const Result<DayIdx> next = add_days(day, 1);
    if (!next.ok()) {
        return next.status();
    }
    const Result<DayRange> range = DayRange::create(day, next.value());
    if (!range.ok()) {
        return range.status();
    }
    return breakdown.add_line(CostLineSpec{CostComponent::Overtime, std::move(actor_id),
                                           range.value(), amount, std::move(note)});
}

std::string day_context(DayIdx day) { return "day=" + std::to_string(day.value()); }

// Each actor's own span on a day: first start to last end over the scenes they are in. Keyed by
// actor index so that the actors come out in index order, whatever the order of the slots.
std::map<std::int32_t, Span> actor_spans(const std::vector<Slot>& slots,
                                         const ProblemInstance& instance) {
    std::map<std::int32_t, Span> spans;
    for (const Slot& slot : slots) {
        for (const ActorIdx actor : instance.scenes()[slot.scene.index()].actors) {
            const auto [found, inserted] =
                spans.try_emplace(actor.value(), Span{slot.start_minute, slot.end_minute});
            if (!inserted) {
                found->second.start = std::min(found->second.start, slot.start_minute);
                found->second.end = std::max(found->second.end, slot.end_minute);
            }
        }
    }
    return spans;
}

// The terms of `actor`, or nothing. `terms` is sorted by actor index.
const ActorOvertimeTerms* find_terms(const std::vector<ActorOvertimeTerms>& terms, ActorIdx actor) {
    const auto found = std::lower_bound(
        terms.begin(), terms.end(), actor,
        [](const ActorOvertimeTerms& term, ActorIdx wanted) { return term.actor < wanted; });
    return (found != terms.end() && found->actor == actor) ? &*found : nullptr;
}

// The actor-days that are in overtime and have no terms: how many, and the first.
struct Unpriced {
    std::size_t count = 0;
    std::string first;
};

// Prices one actor's `over` minutes of overtime on `day` and adds the entry, the line and the
// amount to `plan`. Nothing is added when the status is not OK.
Status price_actor(const ActorOvertimeTerms& term, const std::string& actor_id,
                   const DayOvertime& day, const Span& on_call, std::int32_t over,
                   OvertimePlan& plan) {
    const Result<Money> amount = overtime_pay(term.hourly_rate, over, term.multiplier_percent);
    if (!amount.ok()) {
        return amount.status();
    }
    const Result<Money> total = add(plan.total, amount.value());
    if (!total.ok()) {
        return total.status();
    }
    if (Status s = add_overtime_line(plan.breakdown, actor_id, day.day, amount.value(),
                                     std::to_string(over) + " min over the " +
                                         std::to_string(day.limit_minutes) + " min day at " +
                                         std::to_string(term.multiplier_percent) + "%");
        !s.ok()) {
        return s;
    }
    plan.total = total.value();
    plan.actors.push_back(
        ActorOvertime{day.day, term.actor, on_call.length(), over, amount.value()});
    return Status{};
}

// Prices every actor of `day` who is on call beyond the day's regular length. An actor in overtime
// who has no terms is counted in `unpriced` and skipped, so the whole schedule can be scanned.
Status price_day(const std::vector<ActorOvertimeTerms>& terms, const Schedule& schedule,
                 const ProblemInstance& instance, const DayOvertime& day, OvertimePlan& plan,
                 Unpriced& unpriced) {
    for (const auto& [actor_value, span] : actor_spans(schedule.slots_of(day.day), instance)) {
        const std::int32_t over = std::max(0, span.length() - day.limit_minutes);
        if (over == 0) {
            continue;
        }
        const ActorIdx actor{actor_value};
        const std::string& actor_id = instance.actors()[actor.index()].external_id();
        const ActorOvertimeTerms* term = find_terms(terms, actor);
        if (term == nullptr) {
            if (unpriced.count++ == 0) {
                unpriced.first = "actor " + actor_id + ", " + day_context(day.day);
            }
            continue;
        }
        if (Status s = price_actor(*term, actor_id, day, span, over, plan); !s.ok()) {
            return s;
        }
    }
    return Status{};
}

// The schedule is for the instance, and every term is for an actor the instance has.
Status check_inputs(const std::vector<ActorOvertimeTerms>& terms, const Schedule& schedule,
                    const ProblemInstance& instance) {
    if (schedule.scene_count() != instance.scene_count() ||
        schedule.day_count() != instance.day_count()) {
        return Status::error(StatusCode::InvalidArgument, "the schedule is not for this instance",
                             "schedule has " + std::to_string(schedule.scene_count()) +
                                 " scenes and " + std::to_string(schedule.day_count()) +
                                 " days, instance has " + std::to_string(instance.scene_count()) +
                                 " scenes and " + std::to_string(instance.day_count()) + " days");
    }
    const auto actor_count = static_cast<std::int32_t>(instance.actors().size());
    for (const ActorOvertimeTerms& term : terms) {
        if (term.actor.value() >= actor_count) {
            return Status::error(StatusCode::NotFound,
                                 "overtime terms are for an actor the instance does not have",
                                 "actor index " + std::to_string(term.actor.value()));
        }
    }
    return Status{};
}

}  // namespace

// ---- Days ---------------------------------------------------------------------------------------

Result<std::vector<DayOvertime>> compute_day_overtime(const Schedule& schedule,
                                                      const ProductionCalendar& calendar) noexcept {
    std::vector<DayOvertime> days;
    std::size_t violations = 0;
    std::string first_violation;  // the context of the first day that breaks a limit

    for (std::int32_t index = 0; index < schedule.day_count(); ++index) {
        const DayIdx day{index};
        const std::vector<Slot>& slots = schedule.slots_of(day);
        if (slots.empty()) {
            continue;  // not a shooting day
        }
        const std::int32_t worked = span_of(slots).length();

        // No regular day, so nothing to measure against and nothing to price: a hard breach.
        if (!calendar.is_working_day(day)) {
            if (violations++ == 0) {
                first_violation = day_context(day) + ", the calendar does not work this day";
            }
            continue;
        }

        // The calendar's capacity is net of meals; the span includes them (the schedule has no meal
        // slot, so the break is a gap inside the day), so the meals taken that day are added back.
        // Both terms are at most 1440 together: capacity never exceeds the hours minus the meals.
        const std::int32_t limit =
            calendar.day_capacity_minutes(day) + calendar.meal_minutes_for_day(day);
        const std::int32_t overtime = std::max(0, worked - limit);

        if (overtime > calendar.overtime_limit_minutes()) {
            if (violations++ == 0) {
                first_violation = day_context(day) + ", " + std::to_string(worked) +
                                  " minutes worked, regular day " + std::to_string(limit) +
                                  " plus at most " +
                                  std::to_string(calendar.overtime_limit_minutes()) + " overtime";
            }
            continue;
        }
        days.push_back(DayOvertime{day, worked, limit, overtime});
    }

    if (violations > 0) {
        return Status::error(
            StatusCode::ConstraintViolation,
            std::to_string(violations) +
                " shooting day(s) break the calendar's daily limits: a day it does "
                "not work, or one longer than the regular day plus the overtime "
                "allowed; a hard limit is not priced as overtime",
            first_violation);
    }
    return days;
}

// ---- The costing --------------------------------------------------------------------------------

Result<OvertimeCosting> OvertimeCosting::create(Currency currency,
                                                std::vector<ActorOvertimeTerms> terms) noexcept {
    for (const ActorOvertimeTerms& term : terms) {
        const std::string context = "actor index " + std::to_string(term.actor.value());
        if (!term.actor.valid()) {
            return Status::error(StatusCode::InvalidArgument,
                                 "overtime terms need a valid actor index", context);
        }
        if (term.hourly_rate.currency() != currency) {
            return Status::error(StatusCode::InvalidArgument,
                                 "an overtime rate must be in the currency of the costing",
                                 context);
        }
        if (term.hourly_rate.minor_units() < 0) {
            return Status::error(StatusCode::InvalidArgument,
                                 "an overtime rate must not be negative", context);
        }
        if (term.multiplier_percent < kMinPercent) {
            return Status::error(
                StatusCode::InvalidArgument,
                "an overtime multiplier is a percentage of at least 100",
                context + ", multiplier=" + std::to_string(term.multiplier_percent));
        }
    }

    std::stable_sort(
        terms.begin(), terms.end(),
        [](const ActorOvertimeTerms& a, const ActorOvertimeTerms& b) { return a.actor < b.actor; });
    const auto duplicate = std::adjacent_find(
        terms.begin(), terms.end(), [](const ActorOvertimeTerms& a, const ActorOvertimeTerms& b) {
            return a.actor == b.actor;
        });
    if (duplicate != terms.end()) {
        return Status::error(StatusCode::AlreadyExists, "an actor has two sets of overtime terms",
                             "actor index " + std::to_string(duplicate->actor.value()));
    }
    return OvertimeCosting{currency, std::move(terms)};
}

Result<OvertimePlan> OvertimeCosting::price(const Schedule& schedule,
                                            const ProblemInstance& instance) const noexcept {
    if (Status s = check_inputs(terms_, schedule, instance); !s.ok()) {
        return s;
    }
    Result<std::vector<DayOvertime>> measured = compute_day_overtime(schedule, instance.calendar());
    if (!measured.ok()) {
        return measured.status();
    }
    OvertimePlan plan{
        std::move(measured).value(), {}, Money::zero(currency_), CostBreakdown{currency_}};

    Unpriced unpriced;
    for (const DayOvertime& day : plan.days) {
        if (day.overtime_minutes == 0) {
            continue;  // an actor's span is within the day's, so nobody is over either
        }
        if (Status s = price_day(terms_, schedule, instance, day, plan, unpriced); !s.ok()) {
            return s;
        }
    }

    if (unpriced.count > 0) {
        return Status::error(StatusCode::NotFound,
                             std::to_string(unpriced.count) +
                                 " actor-day(s) are in overtime and have no overtime terms",
                             unpriced.first);
    }
    return plan;
}

}  // namespace cuecut::engine
