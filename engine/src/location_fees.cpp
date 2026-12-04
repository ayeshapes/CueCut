#include "cuecut/engine/location_fees.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

// The fee of `location`, or nothing. `fees` is sorted by location index.
const LocationFee* find_fee(const std::vector<LocationFee>& fees, LocationIdx location) {
    const auto found = std::lower_bound(
        fees.begin(), fees.end(), location,
        [](const LocationFee& fee, LocationIdx wanted) { return fee.location < wanted; });
    return (found != fees.end() && found->location == location) ? &*found : nullptr;
}

// The schedule is for the instance, and every fee is for a location the instance has.
Status check_inputs(const std::vector<LocationFee>& fees, const Schedule& schedule,
                    const ProblemInstance& instance) {
    if (schedule.scene_count() != instance.scene_count() ||
        schedule.day_count() != instance.day_count()) {
        return Status::error(StatusCode::InvalidArgument, "the schedule is not for this instance",
                             "schedule has " + std::to_string(schedule.scene_count()) +
                                 " scenes and " + std::to_string(schedule.day_count()) +
                                 " days, instance has " + std::to_string(instance.scene_count()) +
                                 " scenes and " + std::to_string(instance.day_count()) + " days");
    }
    const auto location_count = static_cast<std::int32_t>(instance.locations().size());
    for (const LocationFee& fee : fees) {
        if (fee.location.value() >= location_count) {
            return Status::error(StatusCode::NotFound,
                                 "a location fee is for a location the instance does not have",
                                 "location index " + std::to_string(fee.location.value()));
        }
    }
    return Status{};
}

// The location-days that are in use and have no fee: how many, and the first.
struct Unpriced {
    std::size_t count = 0;
    std::string first;
};

// The distinct locations used on `day`, by location index.
std::vector<LocationIdx> locations_used(const Schedule& schedule, const ProblemInstance& instance,
                                        DayIdx day) {
    std::vector<LocationIdx> used;
    for (const Slot& slot : schedule.slots_of(day)) {
        used.push_back(instance.scenes()[slot.scene.index()].location);
    }
    std::sort(used.begin(), used.end());
    used.erase(std::unique(used.begin(), used.end()), used.end());
    return used;
}

Status add_charge(LocationFeePlan& plan, const ProblemInstance& instance,
                  const LocationDayCharge& charge) {
    const Result<DayIdx> next = add_days(charge.day, 1);
    if (!next.ok()) {
        return next.status();
    }
    const Result<DayRange> range = DayRange::create(charge.day, next.value());
    if (!range.ok()) {
        return range.status();
    }
    const Result<Money> total = add(plan.total, charge.amount);
    if (!total.ok()) {
        return total.status();
    }
    const std::string& id = instance.locations()[charge.location.index()].external_id();
    if (const Status status = plan.breakdown.add_line(CostLineSpec{
            CostComponent::Location, id, range.value(), charge.amount,
            "location fee for " + id + " on day " + std::to_string(charge.day.value())});
        !status.ok()) {
        return status;
    }
    plan.total = total.value();
    plan.charges.push_back(charge);
    return Status{};
}

}  // namespace

Result<LocationFees> LocationFees::create(Currency currency,
                                          std::vector<LocationFee> fees) noexcept {
    for (const LocationFee& fee : fees) {
        const std::string context = "location index " + std::to_string(fee.location.value());
        if (!fee.location.valid()) {
            return Status::error(StatusCode::InvalidArgument,
                                 "a location fee needs a valid location index", context);
        }
        if (fee.fee_per_day.currency() != currency) {
            return Status::error(StatusCode::InvalidArgument,
                                 "a location fee must be in the currency of the costing", context);
        }
        if (fee.fee_per_day.minor_units() < 0) {
            return Status::error(StatusCode::InvalidArgument, "a location fee must not be negative",
                                 context);
        }
    }
    std::stable_sort(fees.begin(), fees.end(), [](const LocationFee& a, const LocationFee& b) {
        return a.location < b.location;
    });
    const auto duplicate = std::adjacent_find(
        fees.begin(), fees.end(),
        [](const LocationFee& a, const LocationFee& b) { return a.location == b.location; });
    if (duplicate != fees.end()) {
        return Status::error(StatusCode::AlreadyExists, "a location has two fees",
                             "location index " + std::to_string(duplicate->location.value()));
    }
    return LocationFees{currency, std::move(fees)};
}

Result<LocationFeePlan> LocationFees::price(const Schedule& schedule,
                                            const ProblemInstance& instance) const noexcept {
    if (const Status status = check_inputs(fees_, schedule, instance); !status.ok()) {
        return status;
    }
    LocationFeePlan plan{{}, Money::zero(currency_), CostBreakdown{currency_}};
    Unpriced unpriced;

    for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
        const DayIdx day{d};
        for (const LocationIdx location : locations_used(schedule, instance, day)) {
            const LocationFee* fee = find_fee(fees_, location);
            if (fee == nullptr) {
                if (unpriced.count++ == 0) {
                    unpriced.first = "day=" + std::to_string(d) + ", location " +
                                     instance.locations()[location.index()].external_id();
                }
                continue;  // reported below, never priced as free
            }
            if (const Status status =
                    add_charge(plan, instance, LocationDayCharge{day, location, fee->fee_per_day});
                !status.ok()) {
                return status;
            }
        }
    }
    if (unpriced.count > 0) {
        return Status::error(
            StatusCode::NotFound,
            std::to_string(unpriced.count) + " location-day(s) are in use and have no location fee",
            "first: " + unpriced.first);
    }
    return plan;
}

}  // namespace cuecut::engine
