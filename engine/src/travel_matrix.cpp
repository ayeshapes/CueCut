#include "cuecut/engine/travel_matrix.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace cuecut::engine {

namespace {

Status invalid_travel(std::string message, const std::string& detail) {
    std::string context = "travel matrix";
    if (!detail.empty()) {
        context += ": ";
        context += detail;
    }
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

std::string pair_detail(LocationIdx from, LocationIdx to) {
    return "from=" + std::to_string(from.value()) + ", to=" + std::to_string(to.value());
}

}  // namespace

TravelMatrix::TravelMatrix(std::int32_t location_count, Currency currency)
    : location_count_(location_count),
      currency_(currency),
      legs_(static_cast<std::size_t>(location_count) * static_cast<std::size_t>(location_count)) {
    for (std::int32_t i = 0; i < location_count_; ++i) {
        legs_[slot(LocationIdx{i}, LocationIdx{i})] = TravelLeg{0, Money::zero(currency_)};
    }
}

Result<TravelMatrix> TravelMatrix::create(std::int32_t location_count, Currency currency) noexcept {
    if (location_count < 0) {
        return invalid_travel("location count must not be negative",
                              "location_count=" + std::to_string(location_count));
    }
    return TravelMatrix{location_count, currency};
}

bool TravelMatrix::in_range(LocationIdx idx) const noexcept {
    return idx.valid() && idx.value() < location_count_;
}

std::size_t TravelMatrix::slot(LocationIdx from, LocationIdx to) const noexcept {
    return from.index() * static_cast<std::size_t>(location_count_) + to.index();
}

Status TravelMatrix::set(LocationIdx from, LocationIdx to, TravelLeg leg) noexcept {
    if (!in_range(from) || !in_range(to)) {
        return invalid_travel("location is not part of this matrix; valid locations are 0.." +
                                  std::to_string(location_count_ - 1),
                              pair_detail(from, to));
    }
    if (leg.cost.currency() != currency_) {
        return invalid_travel("travel cost is not in the matrix's currency",
                              pair_detail(from, to) +
                                  ", cost currency=" + std::string{leg.cost.currency().code()} +
                                  ", matrix currency=" + std::string{currency_.code()});
    }
    if (leg.duration_minutes < 0) {
        return invalid_travel(
            "travel duration must not be negative",
            pair_detail(from, to) + ", duration_minutes=" + std::to_string(leg.duration_minutes));
    }
    if (leg.cost.minor_units() < 0) {
        return invalid_travel(
            "travel cost must not be negative",
            pair_detail(from, to) + ", cost=" + std::to_string(leg.cost.minor_units()));
    }
    if (from == to) {
        if (!(leg == TravelLeg{0, Money::zero(currency_)})) {
            return invalid_travel("travel from a location to itself is always zero",
                                  pair_detail(from, to) +
                                      ", duration_minutes=" + std::to_string(leg.duration_minutes) +
                                      ", cost=" + std::to_string(leg.cost.minor_units()));
        }
        return Status{};  // already zero
    }
    legs_[slot(from, to)] = leg;
    return Status{};
}

Status TravelMatrix::set_symmetric(LocationIdx a, LocationIdx b, TravelLeg leg) noexcept {
    // Validate once through the first write; the reverse write cannot then fail,
    // because it checks the same index range and the same leg. `set` changes
    // nothing on error, so this is all-or-nothing.
    Status forward = set(a, b, leg);
    if (!forward.ok()) {
        return forward;
    }
    return set(b, a, leg);
}

Result<TravelLeg> TravelMatrix::leg(LocationIdx from, LocationIdx to) const noexcept {
    if (!in_range(from) || !in_range(to)) {
        return invalid_travel("location is not part of this matrix; valid locations are 0.." +
                                  std::to_string(location_count_ - 1),
                              pair_detail(from, to));
    }
    const std::optional<TravelLeg>& stated = legs_[slot(from, to)];
    if (!stated.has_value()) {
        return Status::error(StatusCode::NotFound,
                             "travel between these locations was never stated",
                             "travel matrix: " + pair_detail(from, to));
    }
    return *stated;
}

bool TravelMatrix::has_leg(LocationIdx from, LocationIdx to) const noexcept {
    return in_range(from) && in_range(to) && legs_[slot(from, to)].has_value();
}

std::vector<MissingPair> TravelMatrix::missing_pairs() const {
    std::vector<MissingPair> missing;
    for (std::int32_t from = 0; from < location_count_; ++from) {
        for (std::int32_t to = 0; to < location_count_; ++to) {
            if (!has_leg(LocationIdx{from}, LocationIdx{to})) {
                missing.push_back(MissingPair{LocationIdx{from}, LocationIdx{to}});
            }
        }
    }
    return missing;
}

bool TravelMatrix::is_complete() const noexcept {
    return std::all_of(legs_.begin(), legs_.end(),
                       [](const std::optional<TravelLeg>& stated) { return stated.has_value(); });
}

}  // namespace cuecut::engine
