#include "cuecut/engine/drop_and_pickup.hpp"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

Status invalid(std::string message, std::string context) {
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

// ---- Input checks --------------------------------------------------------------------------

// `days` are valid and strictly increasing.
Status check_days(const std::vector<DayIdx>& days, const char* what) {
    for (std::size_t i = 0; i < days.size(); ++i) {
        if (!days[i].valid()) {
            return invalid("a day index is not valid",
                           std::string{what} + "[" + std::to_string(i) + "]");
        }
        if (i > 0 && days[i] <= days[i - 1]) {
            return invalid("days must be strictly increasing",
                           std::string{what} + "[" + std::to_string(i) + "]");
        }
    }
    return {};
}

// An amount that is in the plan's currency and not negative.
Status check_amount(const Money& amount, const Currency& currency, const char* what) {
    if (amount.currency() != currency) {
        return invalid("amounts must all be in one currency", what);
    }
    if (amount.minor_units() < 0) {
        return invalid("an amount must not be negative", what);
    }
    return {};
}

Status check_input(const DropAndPickupInput& input) {
    if (input.actor_id.empty()) {
        return invalid("the actor id must not be empty", "actor_id");
    }
    if (input.min_release_days < 1) {
        return invalid("the minimum release length must be at least 1 day",
                       "min_release_days=" + std::to_string(input.min_release_days));
    }
    const Currency& currency = input.hold_day_rate.currency();
    for (const Status& status : {check_amount(input.hold_day_rate, currency, "hold_day_rate"),
                                 check_amount(input.pickup_fee, currency, "pickup_fee"),
                                 check_amount(input.restart_cost, currency, "restart_cost")}) {
        if (!status.ok()) {
            return status;
        }
    }
    if (const Status status = check_days(input.days_worked, "days_worked"); !status.ok()) {
        return status;
    }
    if (const Status status = check_days(input.shooting_days, "shooting_days"); !status.ok()) {
        return status;
    }
    // Both lists are sorted, so a single pass finds a working day that is not a shooting day.
    for (const DayIdx day : input.days_worked) {
        if (!std::binary_search(input.shooting_days.begin(), input.shooting_days.end(), day)) {
            return invalid("a working day must be a shooting day",
                           "day " + std::to_string(day.value()));
        }
    }
    return {};
}

// ---- Gaps ----------------------------------------------------------------------------------

// What is known about a gap before it is priced.
struct RawGap {
    DayIdx after_day;
    DayIdx before_day;
    std::vector<DayIdx> days;  // the shooting days strictly between, never empty
};

// The gap after working day `from` and before working day `to`, or nothing when no shooting day
// lies between them. `from` and `to` are shooting days, `from < to` (checked by the caller).
std::optional<RawGap> find_gap(const std::vector<DayIdx>& shooting, DayIdx from, DayIdx to) {
    const auto first = std::upper_bound(shooting.begin(), shooting.end(), from);
    const auto last = std::lower_bound(shooting.begin(), shooting.end(), to);
    if (first >= last) {
        return std::nullopt;
    }
    return RawGap{from, to, std::vector<DayIdx>(first, last)};
}

// ---- Pricing -------------------------------------------------------------------------------

// A gap with its two options priced, before the choice.
struct PricedGap {
    RawGap gap;
    bool permitted;
    Money hold_cost;
    std::optional<Money> release_cost;
};

Result<PricedGap> price_gap(RawGap gap, const DropAndPickupInput& input) {
    const std::int32_t length = static_cast<std::int32_t>(gap.days.size());
    // TODO(M4-NEW): the hold cost must be the `actor_hold` rule's price for these days (a tier, a
    // day outside the contract window), not length * rate. See cost-model.md, "Open: the hold
    // cost of a gap once hold pay has tiers", and ADR 0013.
    const Result<Money> hold = multiply(input.hold_day_rate, length);
    if (!hold.ok()) {
        return hold.status();
    }
    const bool permitted = input.release_allowed && length >= input.min_release_days;
    std::optional<Money> release;
    if (permitted) {
        const Result<Money> sum = add(input.pickup_fee, input.restart_cost);
        if (!sum.ok()) {
            return sum.status();
        }
        release = sum.value();
    }
    return PricedGap{std::move(gap), permitted, hold.value(), release};
}

// The cheaper legal option. Release only when it is permitted and STRICTLY cheaper: a tie is
// held (cost-model.md, ADR 0013).
Result<GapChoice> choose(const PricedGap& priced) {
    if (!priced.release_cost.has_value()) {
        return GapChoice::Hold;
    }
    const Result<std::strong_ordering> order = compare(*priced.release_cost, priced.hold_cost);
    if (!order.ok()) {
        return order.status();
    }
    return order.value() < 0 ? GapChoice::Release : GapChoice::Hold;
}

Status add_hold_lines(CostBreakdown& breakdown, const std::string& actor, const RawGap& gap,
                      const Money& rate) {
    std::size_t k = 0;
    for (const DayIdx day : gap.days) {
        ++k;
        const Result<DayIdx> next = add_days(day, 1);
        if (!next.ok()) {
            return next.status();
        }
        const Result<DayRange> range = DayRange::create(day, next.value());
        if (!range.ok()) {
            return range.status();
        }
        const Status status = breakdown.add_line(CostLineSpec{
            CostComponent::ActorHold, actor, range.value(), rate,
            "hold day " + std::to_string(k) + " of " + std::to_string(gap.days.size()) + " (day " +
                std::to_string(day.value()) + ")"});
        if (!status.ok()) {
            return status;
        }
    }
    return {};
}

Status add_release_lines(CostBreakdown& breakdown, const std::string& actor, const RawGap& gap,
                         const DropAndPickupInput& input) {
    const Result<DayIdx> end = add_days(gap.days.back(), 1);
    if (!end.ok()) {
        return end.status();
    }
    const Result<DayRange> range = DayRange::create(gap.days.front(), end.value());
    if (!range.ok()) {
        return range.status();
    }
    const std::string released = "released for " + std::to_string(gap.days.size()) + " day(s)";
    if (const Status status =
            breakdown.add_line(CostLineSpec{CostComponent::ActorPickupFee, actor, range.value(),
                                            input.pickup_fee, "pickup fee, " + released});
        !status.ok()) {
        return status;
    }
    if (input.restart_cost.minor_units() != 0) {
        return breakdown.add_line(CostLineSpec{CostComponent::ActorPickupFee, actor, range.value(),
                                               input.restart_cost, "re-start cost, " + released});
    }
    return {};
}

}  // namespace

std::vector<DayIdx> DropAndPickupPlan::held_days() const {
    std::vector<DayIdx> days;
    for (const GapDecision& gap : gaps) {
        if (gap.choice == GapChoice::Hold) {
            days.insert(days.end(), gap.days.begin(), gap.days.end());
        }
    }
    return days;
}

Result<DropAndPickupPlan> plan_drop_and_pickup(const DropAndPickupInput& input) noexcept {
    if (const Status status = check_input(input); !status.ok()) {
        return status;
    }
    const Currency& currency = input.hold_day_rate.currency();

    // The gaps, each priced, in day order. State k of the program is "the first k + 1 working
    // days are decided": there is one transition per pair of adjacent working days.
    std::vector<PricedGap> priced;
    for (std::size_t k = 1; k < input.days_worked.size(); ++k) {
        std::optional<RawGap> gap =
            find_gap(input.shooting_days, input.days_worked[k - 1], input.days_worked[k]);
        if (!gap.has_value()) {
            continue;
        }
        Result<PricedGap> p = price_gap(std::move(*gap), input);
        if (!p.ok()) {
            return p.status();
        }
        priced.push_back(std::move(p).value());
    }

    // Dynamic program over the working days. best[g] is the cheapest cost of the first g gaps
    // and choice[g] the option that reaches it:
    //
    //     best[0] = 0
    //     best[g + 1] = best[g] + min over the LEGAL options of gap g (hold, or release when
    //                   permitted), a tie going to hold
    //
    // Both options of a gap are added to the same best[g], so the comparison is between the two
    // gap costs and an option that is not chosen is never added (it cannot overflow the total).
    std::vector<Money> best;
    std::vector<GapChoice> choice;
    best.reserve(priced.size() + 1);
    choice.reserve(priced.size());
    best.push_back(Money::zero(currency));
    for (const PricedGap& p : priced) {
        const Result<GapChoice> picked = choose(p);
        if (!picked.ok()) {
            return picked.status();
        }
        const Money& cost = picked.value() == GapChoice::Release ? *p.release_cost : p.hold_cost;
        const Result<Money> next = add(best.back(), cost);
        if (!next.ok()) {
            return next.status();
        }
        choice.push_back(picked.value());
        best.push_back(next.value());
    }

    // The table records the option taken at every transition, so there is nothing to search
    // backwards: read the choices out in gap order and build the decisions and the lines.
    CostBreakdown breakdown{currency};
    std::vector<GapDecision> gaps;
    gaps.reserve(priced.size());
    for (std::size_t g = 0; g < priced.size(); ++g) {
        PricedGap& p = priced[g];
        const Status status =
            choice[g] == GapChoice::Release
                ? add_release_lines(breakdown, input.actor_id, p.gap, input)
                : add_hold_lines(breakdown, input.actor_id, p.gap, input.hold_day_rate);
        if (!status.ok()) {
            return status;
        }
        const Money amount = choice[g] == GapChoice::Release ? *p.release_cost : p.hold_cost;
        const auto length = static_cast<std::int32_t>(p.gap.days.size());
        gaps.push_back(GapDecision{p.gap.after_day, p.gap.before_day, std::move(p.gap.days), length,
                                   p.permitted, p.hold_cost, p.release_cost, choice[g], amount});
    }
    return DropAndPickupPlan{std::move(gaps), best.back(), std::move(breakdown)};
}

}  // namespace cuecut::engine
