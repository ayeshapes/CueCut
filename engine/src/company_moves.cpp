#include "cuecut/engine/company_moves.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/shortest_path.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

namespace {

constexpr std::int64_t kMinutesPerHour = 60;

Status invalid(std::string message, std::string context) {
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

// ---- Input checks --------------------------------------------------------------------------

Status check_rates(const CompanyMoveRates& rates) {
    if (rates.rate_per_hour.currency() != rates.fixed_charge.currency()) {
        return invalid("the rate per hour and the fixed charge must be in one currency", "rates");
    }
    if (rates.rate_per_hour.minor_units() < 0) {
        return invalid("the rate per hour must not be negative",
                       "rate_per_hour=" + std::to_string(rates.rate_per_hour.minor_units()));
    }
    if (rates.fixed_charge.minor_units() < 0) {
        return invalid("the fixed charge must not be negative",
                       "fixed_charge=" + std::to_string(rates.fixed_charge.minor_units()));
    }
    return {};
}

// The schedule and the matrix must both be for this instance, or a scene or a location index
// would mean something else in one of them.
Status check_same_problem(const Schedule& schedule, const TravelMatrix& closure,
                          const ProblemInstance& instance) {
    if (schedule.scene_count() != instance.scene_count()) {
        return invalid("the schedule is not for this instance: the number of scenes differs",
                       "schedule scenes=" + std::to_string(schedule.scene_count()) +
                           ", instance scenes=" + std::to_string(instance.scene_count()));
    }
    const auto locations = static_cast<std::int32_t>(instance.locations().size());
    if (closure.location_count() != locations) {
        return invalid("the travel matrix does not cover the instance's locations",
                       "matrix locations=" + std::to_string(closure.location_count()) +
                           ", instance locations=" + std::to_string(locations));
    }
    return {};
}

// ---- Pricing one move ----------------------------------------------------------------------

// rate * minutes / 60 in whole minor units, rounded half up once (ADR 0011 does the same for an
// hourly actor rate). rate * minutes must fit in int64.
Result<Money> travel_charge(const Money& rate_per_hour, std::int32_t minutes) {
    const Result<Money> scaled = multiply(rate_per_hour, minutes);
    if (!scaled.ok()) {
        return scaled.status();
    }
    return divide(scaled.value(), kMinutesPerHour, RoundingMode::HalfUp);
}

// The two consecutive scenes of a day a move happens between, and where they are.
struct Hop {
    DayIdx day;
    SceneIdx from_scene;
    SceneIdx to_scene;
    LocationIdx from_location;
    LocationIdx to_location;
};

Result<CompanyMove> price_move(const Hop& hop, std::int32_t travel_minutes,
                               const CompanyMoveRates& rates) {
    const Result<Money> travel = travel_charge(rates.rate_per_hour, travel_minutes);
    if (!travel.ok()) {
        return travel.status();
    }
    const Result<Money> amount = add(travel.value(), rates.fixed_charge);
    if (!amount.ok()) {
        return amount.status();
    }
    return CompanyMove{hop.day,           hop.from_scene,     hop.to_scene,
                       hop.from_location, hop.to_location,    travel_minutes,
                       travel.value(),    rates.fixed_charge, amount.value()};
}

// ---- Naming things for a person ------------------------------------------------------------

const std::string& location_id(const ProblemInstance& instance, LocationIdx location) {
    return instance.locations()[location.index()].external_id();
}

const std::string& scene_id(const ProblemInstance& instance, SceneIdx scene) {
    return instance.scenes()[scene.index()].external_id;
}

std::string describe(const Hop& hop, const ProblemInstance& instance) {
    return "day " + std::to_string(hop.day.value()) + ", " +
           location_id(instance, hop.from_location) + " to " +
           location_id(instance, hop.to_location) + " (scene " +
           scene_id(instance, hop.from_scene) + " to scene " + scene_id(instance, hop.to_scene) +
           ")";
}

Status add_move_line(CostBreakdown& breakdown, const CompanyMove& move, const Hop& hop,
                     const ProblemInstance& instance) {
    const Result<DayIdx> next = add_days(move.day, 1);
    if (!next.ok()) {
        return next.status();
    }
    const Result<DayRange> range = DayRange::create(move.day, next.value());
    if (!range.ok()) {
        return range.status();
    }
    return breakdown.add_line(
        CostLineSpec{CostComponent::CompanyMove, location_id(instance, move.to_location),
                     range.value(), move.amount,
                     "company move " + describe(hop, instance) + ": " +
                         std::to_string(move.travel_minutes) + " min travel"});
}

// ---- Moves with no known travel time -------------------------------------------------------

// Collects the moves that cannot be priced, so they are all reported and none is silently free.
class UnpricedMoves {
public:
    void note(const Hop& hop, const ProblemInstance& instance) {
        if (count_ == 0) {
            first_ = describe(hop, instance);
        }
        ++count_;
    }

    [[nodiscard]] bool any() const noexcept { return count_ > 0; }

    [[nodiscard]] Status to_status() const {
        return Status::error(StatusCode::NotFound,
                             std::to_string(count_) +
                                 " company move(s) have no known travel time and cannot be priced",
                             "first: " + first_);
    }

private:
    std::int32_t count_ = 0;
    std::string first_;
};

}  // namespace

Result<CompanyMoveCosting> CompanyMoveCosting::create(const TravelMatrix& stated,
                                                      const CompanyMoveRates& rates) noexcept {
    if (const Status status = check_rates(rates); !status.ok()) {
        return status;
    }
    Result<TravelMatrix> closure = travel_closure(stated);
    if (!closure.ok()) {
        return closure.status();
    }
    return CompanyMoveCosting{std::move(closure).value(), rates};
}

Result<CompanyMovePlan> CompanyMoveCosting::price(const Schedule& schedule,
                                                  const ProblemInstance& instance) const noexcept {
    if (const Status status = check_same_problem(schedule, closure_, instance); !status.ok()) {
        return status;
    }
    const Currency& currency = rates_.rate_per_hour.currency();
    CompanyMovePlan plan{{}, Money::zero(currency), CostBreakdown{currency}};
    UnpricedMoves unpriced;

    for (std::int32_t d = 0; d < schedule.day_count(); ++d) {
        const DayIdx day{d};
        const std::vector<Slot>& slots = schedule.slots_of(day);
        for (std::size_t i = 1; i < slots.size(); ++i) {
            const SceneIdx from = slots[i - 1].scene;
            const SceneIdx to = slots[i].scene;
            const Hop hop{day, from, to, instance.scenes()[from.index()].location,
                          instance.scenes()[to.index()].location};
            if (hop.from_location == hop.to_location) {
                continue;  // two scenes at one location: no move
            }
            const Result<TravelLeg> leg = closure_.leg(hop.from_location, hop.to_location);
            if (!leg.ok()) {
                if (leg.status().code() != StatusCode::NotFound) {
                    return leg.status();
                }
                unpriced.note(hop, instance);  // no route: reported below, never priced as 0
                continue;
            }
            Result<CompanyMove> move = price_move(hop, leg.value().duration_minutes, rates_);
            if (!move.ok()) {
                return move.status();
            }
            if (const Status status = add_move_line(plan.breakdown, move.value(), hop, instance);
                !status.ok()) {
                return status;
            }
            const Result<Money> total = add(plan.total, move.value().amount);
            if (!total.ok()) {
                return total.status();
            }
            plan.total = total.value();
            plan.moves.push_back(std::move(move).value());
        }
    }
    if (unpriced.any()) {
        return unpriced.to_status();
    }
    return plan;
}

}  // namespace cuecut::engine
